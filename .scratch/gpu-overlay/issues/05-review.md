# Обзор и исправления
Status: resolved (codex/gpu-review-fixes)
Blocked by: 04, 06

Spec: ../spec.md

Claimed by fresh single implementer in codex/gpu-review-fixes. Confirmed test
seams remain FishWorld and public Application/SpriteRenderer. The native menu
action is exposed to UI callers; no private command IDs or GPU fault hooks.

## Independent review axes

Baseline: 8cc2218...d8e9355. Standards: 0 hard violations and 1 nonblocking
duplication smell. Spec: 3 P2 findings. Full review evidence was supplied by
the integrator in chat workspace work/review-findings.txt.
Integrator-reported independent targeted re-review: Standards PASS (shared
runner resolves duplication); Spec PASS (all 3 findings resolved, no remaining
concern). Independent merged cadence measurement remains with the integrator.

## Standards resolution

The nonblocking duplication finding in the native-test desktop/thread runners
is resolved by tests/native_desktop.h. renderer_smoke, overlay_host_tests,
application_smoke and performance_benchmark share desktop creation, fresh
worker attachment, restoration, exception propagation, join and checked
desktop close. Scenarios, the overlay underlay child mode, benchmark
invariants/CSV and the no-readback timing path stay local. Desktop permissions
include DESKTOP_CREATEMENU for the real native menu test.

## Spec resolution

1. P2: coarse MsgWait timeout limited Run cadence. Application::Run now owns
a high-resolution one-shot waitable timer and waits for either its deadline
or UI input. No timeBeginPeriod/global timer change. The original native
probe is RED evidence (35.880 submissions/s). A copied probe against the fix,
with no timer-period calls or winmm linkage, gave 149 submissions / 2.5158s =
59.225/s (16.885ms mean). This is submission cadence, not displayed FPS.
Win10 1703 uses an ordinary one-shot fallback when the high-resolution flag
is unsupported; OS rounding remains possible there and the fallback has not
been run on old Windows. Run and menu use one monotonic sample/deadline,
without a catch-up queue.

2. P2: setTargets did not recover when createTargets first observed device
loss. It now recognizes the same HRESULTs as render, clears partial targets,
records the removal reason, and invokes one full rebuild that retries the
requested new target descriptions. Other failures or failed rebuilds propagate
with no targets attached. Header contract updated. Existing real native
topology/full GPU rebuild/readback scenarios passed; natural device loss
inside createTargets was not injected and this specific catch branch remains
untested. No user GPU reset or public fault hook was introduced.

3. P2: synchronous TrackPopupMenu froze animation while Run was suspended.
Public UI action ShowTrayMenu(POINT) opens the production Russian Win32 popup
at a supplied physical screen point; the tray callback supplies the cursor
position. This lets a private desktop avoid GetCursorPos access to the input
desktop. A 350ms native EndMenu timer test was genuinely RED before scheduling:
animationTime/presents remained unchanged. It is GREEN with the temporary
controller WM_TIMER using the same sampler as Run, so menu elapsed time is
not counted twice after return. The timer is scoped/removed on errors too;
callback exceptions are recorded, end the menu, and rethrow after callback
return. No private command IDs, active-desktop input or menu replacement.

## Final validation

- MSVC19.42/SDK10.0.26100.0, x64 + Win32 Release configure/build with
  BUILD_BENCHMARK=ON: successful, no warnings. Both CTest suites pass 5/5.
- Hardware benchmark smoke --warmup1 --samples3 completed all four sizes
  100/300/1000/5000 and checked unchanged window/atlas/present invariants.
  This short smoke adds no performance claim to the existing long benchmark.
- dumpbin dependencies remain system DLLs only for both GUI EXEs;
  sizes483328/423424 bytes. GUI and benchmark EXEs remain under
  work/build-x64/Release and work/build-x86/Release for the integrator.
- docs/validation.md distinguishes the actual assembled GUI preview (animation
  visible over blue receiver, --no-autostart registry unchanged) from the
  separate component input probe. Actual notification-area clicking was not
  completed. Menu animation is covered by the native private-desktop test.
- README explicitly records preserved WitcherSigns as upstream no-op.
- Latest gpu-overlay is included. Independent merged cadence rerun, remote
  Actions and temporary worktree cleanup remain integration responsibilities.

Применить code-review к gpu-overlay относительно 8cc2218: независимые свежие агенты Standards и Spec. Все замечания исправляет новый implementer в своём worktree через tdd; merge через merger. Повторить нужные проверки. Status: resolved после фактического исправления. Временные worktree исполнителей удалить, integration branch сохранить и опубликовать если доступна запись в origin.

