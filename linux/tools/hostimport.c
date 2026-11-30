// Teste: o RADV importa (VK_EXT_external_memory_host) memória anônima e memória shm MAP_SHARED (como a guest do rexglue)?
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <dlfcn.h>
#define F(n) static PFN_##n n;
F(vkCreateInstance) F(vkEnumeratePhysicalDevices) F(vkCreateDevice) F(vkGetDeviceProcAddr) F(vkAllocateMemory) F(vkFreeMemory)
#undef F
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>

static VkDevice dev; static VkPhysicalDevice pd; static PFN_vkGetMemoryHostPointerPropertiesEXT gp;

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }

static void try_import(const char* name, void* p, size_t size) {
  VkMemoryHostPointerPropertiesEXT hp = {VK_STRUCTURE_TYPE_MEMORY_HOST_POINTER_PROPERTIES_EXT};
  VkResult r = gp(dev, VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT, p, &hp);
  printf("%s: props r=%d typeBits=0x%x\n", name, r, hp.memoryTypeBits);
  if (r || !hp.memoryTypeBits) return;
  VkImportMemoryHostPointerInfoEXT ii = {VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT, 0,
                                         VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT, p};
  VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &ii, size, (uint32_t)__builtin_ctz(hp.memoryTypeBits)};
  VkDeviceMemory m; double t0 = now();
  r = vkAllocateMemory(dev, &ai, 0, &m);
  printf("%s: import %zu MB r=%d (%.1f ms)\n", name, size >> 20, r, now() - t0);
  if (!r) {
    t0 = now();
    for (int i = 0; i < 100; ++i) mprotect((char*)p + (size_t)i * 65536, 4096, PROT_READ), mprotect((char*)p + (size_t)i * 65536, 4096, PROT_READ | PROT_WRITE);
    printf("%s: 200 mprotect after import: %.2f ms\n", name, now() - t0);
    vkFreeMemory(dev, m, 0);
  }
}

int main(void) {
  void* l = dlopen("libvulkan.so.1", RTLD_NOW); PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)dlsym(l, "vkGetInstanceProcAddr");
  vkCreateInstance = (PFN_vkCreateInstance)gipa(0, "vkCreateInstance");
  VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO, 0, "t", 1, "t", 1, VK_API_VERSION_1_3};
  VkInstanceCreateInfo ici = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, 0, 0, &app};
  VkInstance inst; if (vkCreateInstance(&ici, 0, &inst)) return 1;
  vkEnumeratePhysicalDevices = (PFN_vkEnumeratePhysicalDevices)gipa(inst, "vkEnumeratePhysicalDevices");
  vkCreateDevice = (PFN_vkCreateDevice)gipa(inst, "vkCreateDevice");
  vkGetDeviceProcAddr = (PFN_vkGetDeviceProcAddr)gipa(inst, "vkGetDeviceProcAddr");
  uint32_t n = 1; vkEnumeratePhysicalDevices(inst, &n, &pd);
  float pr = 1; VkDeviceQueueCreateInfo q = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, 0, 0, 0, 1, &pr};
  const char* ext[] = {"VK_EXT_external_memory_host", "VK_KHR_external_memory"};
  VkDeviceCreateInfo dci = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, 0, 0, 1, &q, 0, 0, 2, ext};
  if (vkCreateDevice(pd, &dci, 0, &dev)) { puts("device fail"); return 1; }
  vkAllocateMemory = (PFN_vkAllocateMemory)vkGetDeviceProcAddr(dev, "vkAllocateMemory");
  vkFreeMemory = (PFN_vkFreeMemory)vkGetDeviceProcAddr(dev, "vkFreeMemory");
  gp = (PFN_vkGetMemoryHostPointerPropertiesEXT)vkGetDeviceProcAddr(dev, "vkGetMemoryHostPointerPropertiesEXT");
  const size_t size = (size_t)512 << 20;
  void* a = mmap(0, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); memset(a, 1, size);
  try_import("anon", a, size);
  int fd = shm_open("/hostimport-test", O_RDWR | O_CREAT, 0600); shm_unlink("/hostimport-test"); ftruncate(fd, size);
  void* s = mmap(0, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0); memset(s, 1, size);
  try_import("shm", s, size);
  return 0;
}
