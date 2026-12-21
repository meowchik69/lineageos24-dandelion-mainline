#include <stdint.h>
#include <stddef.h>

/* Raw Linux AArch64 syscalls - zero libc/Bionic ABI dependency */
static inline long sys1(long n, long a0) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a0;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8) : "memory");
    return x0;
}
static inline long sys3(long n, long a0, long a1, long a2) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a0;
    register long x1 __asm__("x1") = a1;
    register long x2 __asm__("x2") = a2;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2) : "memory");
    return x0;
}
static inline long sys6(long n, long a0, long a1, long a2, long a3, long a4, long a5) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a0;
    register long x1 __asm__("x1") = a1;
    register long x2 __asm__("x2") = a2;
    register long x3 __asm__("x3") = a3;
    register long x4 __asm__("x4") = a4;
    register long x5 __asm__("x5") = a5;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5) : "memory");
    return x0;
}

#define __NR_ioctl   29
#define __NR_close   57
#define __NR_lseek   62
#define __NR_munmap  215
#define __NR_mmap    222

#define SEEK_END     2
#define PROT_READ    1
#define PROT_WRITE   2
#define MAP_SHARED   1

#define DMA_BUF_IOCTL_SYNC  0x40086200UL
#define DMA_BUF_SYNC_READ   1UL
#define DMA_BUF_SYNC_WRITE  2UL
#define DMA_BUF_SYNC_RW     (DMA_BUF_SYNC_READ | DMA_BUF_SYNC_WRITE)
#define DMA_BUF_SYNC_START  0UL
#define DMA_BUF_SYNC_END    4UL

typedef struct native_handle {
    int version;
    int numFds;
    int numInts;
    int data[];
} native_handle_t;

typedef struct android_ycbcr {
    void *y;
    void *cb;
    void *cr;
    size_t ystride;
    size_t cstride;
    size_t chroma_step;
    uint32_t reserved[8];
} android_ycbcr_t;

/* Simple lock-free / spinlock map table so unlock() unmaps cleanly */
#define MAX_MAPS 256
struct map_entry {
    const native_handle_t *hnd;
    int fd;
    void *addr;
    size_t size;
};
static struct map_entry g_maps[MAX_MAPS];
static volatile int g_lock = 0;

static void spin_lock(void) {
    while (__sync_lock_test_and_set(&g_lock, 1)) {}
}
static void spin_unlock(void) {
    __sync_lock_release(&g_lock);
}

static int dmabuf_sync(int fd, uint64_t flags) {
    uint64_t f = flags;
    return (int)sys3(__NR_ioctl, fd, (long)DMA_BUF_IOCTL_SYNC, (long)&f);
}

static int gralloc_register(const void *mod, const native_handle_t *hnd) {
    (void)mod; (void)hnd;
    return 0;
}

static int gralloc_unregister(const void *mod, const native_handle_t *hnd) {
    (void)mod; (void)hnd;
    return 0;
}

static int gralloc_lock(const void *mod, const native_handle_t *hnd,
                        int usage, int l, int t, int w, int h, void **vaddr) {
    (void)mod; (void)usage; (void)l; (void)t; (void)w; (void)h;
    if (!hnd || hnd->numFds < 1 || !vaddr) return -22;
    int fd = hnd->data[0];
    if (fd < 0) return -22;
    long sz = sys3(__NR_lseek, fd, 0, SEEK_END);
    if (sz <= 0) return -22;
    long ptr = sys6(__NR_mmap, 0, sz, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (ptr < 0 && ptr >= -4095) return (int)ptr;
    dmabuf_sync(fd, DMA_BUF_SYNC_START | DMA_BUF_SYNC_RW);
    spin_lock();
    for (int i = 0; i < MAX_MAPS; i++) {
        if (g_maps[i].addr == NULL) {
            g_maps[i].hnd = hnd;
            g_maps[i].fd = fd;
            g_maps[i].addr = (void *)ptr;
            g_maps[i].size = (size_t)sz;
            break;
        }
    }
    spin_unlock();
    *vaddr = (void *)ptr;
    return 0;
}

static int gralloc_unlock(const void *mod, const native_handle_t *hnd) {
    (void)mod;
    if (!hnd || hnd->numFds < 1) return -22;
    int fd = hnd->data[0];
    void *addr = NULL;
    size_t sz = 0;
    spin_lock();
    for (int i = 0; i < MAX_MAPS; i++) {
        if (g_maps[i].hnd == hnd && g_maps[i].addr != NULL) {
            addr = g_maps[i].addr;
            sz = g_maps[i].size;
            g_maps[i].hnd = NULL;
            g_maps[i].addr = NULL;
            g_maps[i].size = 0;
            break;
        }
    }
    spin_unlock();
    if (fd >= 0) dmabuf_sync(fd, DMA_BUF_SYNC_END | DMA_BUF_SYNC_RW);
    if (addr && sz) sys3(__NR_munmap, (long)addr, (long)sz, 0);
    return 0;
}

static int gralloc_perform(const void *mod, int op, ...) {
    (void)mod; (void)op;
    return -38; /* -ENOSYS */
}

static int gralloc_lock_ycbcr(const void *mod, const native_handle_t *hnd,
                              int usage, int l, int t, int w, int h,
                              android_ycbcr_t *ycbcr) {
    void *ptr = NULL;
    int r = gralloc_lock(mod, hnd, usage, l, t, w, h, &ptr);
    if (r != 0 || !ycbcr) return r;
    ycbcr->y = ptr;
    ycbcr->cb = (uint8_t *)ptr + (size_t)w * (size_t)h;
    ycbcr->cr = (uint8_t *)ptr + (size_t)w * (size_t)h + 1;
    ycbcr->ystride = (size_t)w;
    ycbcr->cstride = (size_t)w;
    ycbcr->chroma_step = 2;
    return 0;
}

static int gralloc_lock_async(const void *mod, const native_handle_t *hnd,
                              int usage, int l, int t, int w, int h,
                              void **vaddr, int fenceFd) {
    if (fenceFd >= 0) sys1(__NR_close, fenceFd);
    return gralloc_lock(mod, hnd, usage, l, t, w, h, vaddr);
}

static int gralloc_unlock_async(const void *mod, const native_handle_t *hnd,
                                int *fenceFd) {
    if (fenceFd) *fenceFd = -1;
    return gralloc_unlock(mod, hnd);
}

static int gralloc_lock_async_ycbcr(const void *mod, const native_handle_t *hnd,
                                    int usage, int l, int t, int w, int h,
                                    android_ycbcr_t *ycbcr, int fenceFd) {
    if (fenceFd >= 0) sys1(__NR_close, fenceFd);
    return gralloc_lock_ycbcr(mod, hnd, usage, l, t, w, h, ycbcr);
}

static int gralloc_open(const void *mod, const char *name, void **dev) {
    (void)mod; (void)name; (void)dev;
    return -38;
}

struct hw_module_methods_t {
    int (*open)(const void *module, const char *id, void **device);
};

static struct hw_module_methods_t g_methods = {
    .open = gralloc_open,
};

/* Exact 408-byte AOSP 64-bit gralloc_module_t layout */
struct gralloc_module_t {
    uint32_t tag;
    uint16_t module_api_version;
    uint16_t hal_api_version;
    const char *id;
    const char *name;
    const char *author;
    struct hw_module_methods_t *methods;
    void *dso;
    uint64_t reserved_common[32 - 7]; /* total hw_module_t = 248 bytes (0x0f8) */
    int (*registerBuffer)(const void *, const native_handle_t *);
    int (*unregisterBuffer)(const void *, const native_handle_t *);
    int (*lock)(const void *, const native_handle_t *, int, int, int, int, int, void **);
    int (*unlock)(const void *, const native_handle_t *);
    int (*perform)(const void *, int, ...);
    int (*lock_ycbcr)(const void *, const native_handle_t *, int, int, int, int, int, android_ycbcr_t *);
    int (*lockAsync)(const void *, const native_handle_t *, int, int, int, int, int, void **, int);
    int (*unlockAsync)(const void *, const native_handle_t *, int *);
    int (*lockAsync_ycbcr)(const void *, const native_handle_t *, int, int, int, int, int, android_ycbcr_t *, int);
    void *reserved_proc[11]; /* pad to 408 bytes */
};

_Static_assert(offsetof(struct gralloc_module_t, registerBuffer) == 0x0f8, "registerBuffer offset");
_Static_assert(offsetof(struct gralloc_module_t, lock) == 0x108, "lock offset");
_Static_assert(offsetof(struct gralloc_module_t, lockAsync) == 0x128, "lockAsync offset");
_Static_assert(sizeof(struct gralloc_module_t) == 408, "gralloc_module_t size");

__attribute__((visibility("default")))
struct gralloc_module_t HMI = {
    .tag = 0x48574d54, /* HARDWARE_MODULE_TAG */
    .module_api_version = 3,
    .hal_api_version = 0,
    .id = "gralloc",
    .name = "dandelion dmabuf gralloc0",
    .author = "dandelion-mainline",
    .methods = &g_methods,
    .registerBuffer = gralloc_register,
    .unregisterBuffer = gralloc_unregister,
    .lock = gralloc_lock,
    .unlock = gralloc_unlock,
    .perform = gralloc_perform,
    .lock_ycbcr = gralloc_lock_ycbcr,
    .lockAsync = gralloc_lock_async,
    .unlockAsync = gralloc_unlock_async,
    .lockAsync_ycbcr = gralloc_lock_async_ycbcr,
};
