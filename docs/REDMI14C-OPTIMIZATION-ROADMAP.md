# Redmi 14C Winlator optimization roadmap

**Project:** Winlator Ludashi, Redmi 14C only  
**Branch:** `redmi14c-dev`  
**Status date:** 2026-12-22

## Mission and acceptance rules

Optimize the Winlator application and its native integration for the Redmi 14C (MediaTek Helio G81-Ultra / Mali-G52 MC2, 8 GB RAM). This roadmap covers Winlator itself: JNI, memory management, threads, EGL, DisplayX, Vulkan integration, Mali-facing behavior, CPU translators and app-level stability. It does not authorize changes to the Android system driver or OS.

Performance and stability are equal priorities. A change is accepted only when it is correct, has bounded resource use, and does not create an unjustified regression in frame pacing, memory, compatibility or long-session behavior. Prefer measurable improvements over speculative micro-optimizations. Do not tune for one game at the expense of general compatibility.

**Build policy:** intermediate APKs are not to be generated for user installation or installed. CI may compile/test native host targets. Produce a user-testable APK only at a planned validation milestone or final release, after the relevant audits and checks pass.

## Roadmap status

Status labels: **Done** means implementation and the previously recorded checks are complete; **In progress** means active work remains; **Pending** means not started; **Device validation required** means host checks cannot prove behavior on the Redmi 14C.

| Stage | Scope | Status | Notes / exit criteria |
|---|---|---|---|
| 1 | JNI and memory cleanup | **Implementation complete; expanded regression audit in progress** | Earlier cleanup remains in place. Current CI now rechecks JNI entry points, global/local reference handling, drawable/AHardwareBuffer ownership, backing-resource lifetime and cleanup under sanitizers. Device memory-pressure validation remains open. |
| 2 | Threads and synchronization | **Implementation complete; expanded regression audit in progress** | Earlier synchronization fixes were tested on-device. Current CI rechecks fence retirement, concurrent Draw/wait, scene wakeups, Present completion, DisplayX bridge teardown and lock-sensitive resource release. Long-session device validation remains open. |
| 3 | EGL and DisplayX | **Implementation largely complete; host and Android-link validation in progress** | EGL/DisplayX renderer lifecycle and synchronization are being re-audited. Mesa exercises the EGL renderer's real GL path; Android NDK CI links the production ARM64 EGL/DisplayX/JNI sources. Neither proves Mali behavior. Resize flicker/window disappearance during resize remains deferred because the attempted fix did not resolve it. |
| 4 | Vulkan renderer and native integration | **In progress** | Audit swapchain lifecycle, acquire/present/fence ordering, AHardwareBuffer import/cache lifetime, command replay/cache invalidation, synchronization, memory pressure and fallback behavior. Fixed a confirmed teardown leak: cached AHardwareBuffer imports were not released by the Vulkan context destructor because cleanupAllAHBCache() had no call site. Added an ordering regression check. Require real-device Vulkan validation before claiming completion. |
| 5 | Mali-facing adaptation | **Pending** | Validate supported formats/extensions, AHardwareBuffer paths, present modes, memory behavior and driver-specific fallbacks on the stock Redmi 14C graphics stack. No OS/system-driver replacement. |
| 6 | CPU and translation layers (Box64/FEX) | **Pending** | Audit defaults, thread scheduling, translation overhead and compatibility across workloads. Avoid per-game hacks; compare performance and stability before changing presets. |
| 7 | Memory and additional technologies | **Pending** | Improve effective use of 8 GB RAM with measured budgets, cache limits/eviction, lifecycle cleanup and pressure behavior. Track app PSS/RSS and avoid trading stability for peak allocation. |
| 8 | Stabilization and release validation | **In progress, final gate pending** | Maintain host CI, add device-side diagnostic scenarios, test repeated lifecycle transitions and long sessions, compare baseline vs candidate metrics, then create the planned final APK. |

## Validation layers

### A. Continuous host validation

- Compile native host harnesses with warnings and sanitizers where supported.
- Run renderer adapter, synchronization, command-cache, composition, EGL and DisplayX tests.
- Treat Mesa/software-renderer results as logic/regression evidence only. They are not Mali performance or compatibility results.
- Keep APK packaging out of routine native-test runs.

### B. Redmi 14C device validation

At a planned user-test milestone, validate the actual Android/Mali path:

- EGL and Vulkan renderer startup, shutdown and recovery.
- Window create/destroy, resize, fullscreen, minimize/restore, background/foreground and rotation.
- AHardwareBuffer import/reuse/release, fence completion and surface recreation.
- DXVK/VKD3D workloads only as renderer consumers, not as a substitute for testing Winlator's own lifecycle.
- Memory/PSS under idle, scene changes and sustained load; check for monotonic growth and UI starvation.
- Repeated start/stop cycles and long sessions.

### C. Performance and stability evidence

Record baseline and candidate under the same device conditions and workload:

- FPS plus frame-time distribution (average and high-percentile frame time).
- CPU load, app PSS/RSS, GPU timing where available, temperature and throttling.
- Startup/first-frame time, stalls, crashes, visual corruption and recovery behavior.
- Do not infer GPU utilization when the platform does not expose a trustworthy counter.

A host test passing is not sufficient to mark a device-dependent stage complete. A performance claim requires comparable measurements; a stability claim requires lifecycle and sustained-load evidence.

## Current execution order

1. Repair and prove the host native-test workflow. The native harness and Vulkan helper tests already pass; the first EGL run exposed two test-build portability errors, now corrected. The expanded run also covers earlier JNI, memory, window, thread and synchronization stages.
2. Complete the Stage 4 Vulkan code audit and add targeted regression tests for any confirmed defect.
3. Review Stage 3 EGL/DisplayX resource lifetime and cache behavior without reopening the deferred resize-flicker change unless new evidence appears.
4. Implement Stage 5 Mali-facing capability/fallback handling and validate on-device.
5. Continue through CPU/translators, memory and final stabilization.
