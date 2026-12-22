#!/usr/bin/env python3
"""Guard the Vulkan AHardwareBuffer cache against teardown leaks and bad ordering."""
from pathlib import Path

root = Path(__file__).resolve().parents[1]
source = (root / "VulkanRendererContext.cpp").read_text()


def method(signature):
    start = source.index(signature)
    brace = source.index("{", start)
    depth, end = 1, brace + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


destructor = method("VulkanRendererContext::~VulkanRendererContext(")
cleanup = method("void VulkanRendererContext::cleanupAllAHBCache(")
idle = destructor.index("vk_.DeviceWaitIdle(device)")
swapchain = destructor.index("cleanupSwapchain()")
ahb = destructor.index("cleanupAllAHBCache()")
pool = destructor.index("vk_.DestroyDescriptorPool(device, winTexPool")
assert idle < swapchain < ahb < pool, "AHB imports must retire after device idle/swapchain teardown and before descriptor-pool destruction"
for operation in (
    "vk_.FreeDescriptorSets", "vk_.DestroyImageView", "vk_.DestroyImage",
    "vk_.FreeMemory", "AHardwareBuffer_release", "ahbImportCache.clear()",
    "windowAhbs.clear()",
):
    assert operation in cleanup, f"AHB cache cleanup is missing {operation}"
assert destructor.count("cleanupAllAHBCache()") == 1
print("PASS: Vulkan teardown releases cached AHardwareBuffer references and all imported Vulkan objects in safe order")
