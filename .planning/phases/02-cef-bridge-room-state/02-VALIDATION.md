---
phase: 2
slug: cef-bridge-room-state
status: draft
nyquist_compliant: false
wave_0_complete: false
created: 2026-12-13
---

# Phase 2 — Validation Strategy

> Per-phase validation contract for feedback sampling during execution.

---

## Test Infrastructure

| Property | Value |
|----------|-------|
| **Framework** | None — C++ OBS plugin, manual validation only (per D-12) |
| **Config file** | N/A |
| **Quick run command** | `cmake --build build/obs-windows-x64 --config RelWithDebInfo` + manual OBS load test |
| **Full suite command** | Full manual validation checklist (all FR/NFR rows below) |
| **Estimated runtime** | ~30–60 seconds per manual check |

---

## Sampling Rate

- **After every task commit:** Build + manual OBS load test (30–60 sec): copy DLL, launch OBS, verify feature
- **After every plan wave:** Full manual validation checklist (all FR/NFR rows)
- **Before `/gsd:verify-work`:** All manual validation rows green
- **Max feedback latency:** ~60 seconds

---

## Per-Task Verification Map

| Task ID | Plan | Wave | Requirement | Threat Ref | Secure Behavior | Test Type | Automated Command | File Exists | Status |
|---------|------|------|-------------|------------|-----------------|-----------|-------------------|-------------|--------|
| TBD | 01 | 1 | FR-4 | — | N/A | manual | Load plugin in OBS, start room, join guest, verify dock updates | ❌ W0 | ⬜ pending |
| TBD | 01 | 1 | FR-4 | — | N/A | manual | Persistence round-trip: configure room, restart OBS, verify restored | ❌ W0 | ⬜ pending |
| TBD | 01 | 1 | FR-5 | T-2-input-validation | postMessage origin checked | manual | Join guest, mute/unmute, blind/unblind, verify C++ state | ❌ W0 | ⬜ pending |
| TBD | 01 | 1 | FR-5 | — | N/A | manual | Click Mute in dock, verify guest mic toggles | ❌ W0 | ⬜ pending |
| TBD | 01 | 1 | NFR-2 | — | N/A | manual | Start room, exit OBS, verify no lingering CEF processes | ❌ W0 | ⬜ pending |
| TBD | 01 | 1 | NFR-3 | — | N/A | manual | Rapid join/leave + scene switches, no crash | ❌ W0 | ⬜ pending |

*Status: ⬜ pending · ✅ green · ❌ red · ⚠️ flaky*

*(Task IDs filled in by planner — map rows to actual task IDs during plan creation.)*

---

## Wave 0 Requirements

- [ ] No automated test framework exists for C++ OBS plugins — manual validation is the standard (per D-12)
- [ ] No test fixtures for mocking iframe events — would require CEF test harness (out of scope)
- [ ] Framework install: N/A — validation is manual OBS integration test

*(No automated test infrastructure feasible for GUI/plugin phases. Manual validation per D-12 is the agreed standard.)*

---

## Manual-Only Verifications

| Behavior | Requirement | Why Manual | Test Instructions |
|----------|-------------|------------|-------------------|
| GuestJoined/GuestLeft events fire, registry updates | FR-4 | No CEF/iframe test harness; requires live VDO.Ninja room | Load plugin in OBS, start room, join guest via browser, verify dock updates |
| Persistence round-trip across OBS restart | FR-4 | Requires OBS process lifecycle | Configure room, restart OBS, verify room settings restored |
| Inbound iframe events parsed correctly | FR-5 | Requires live WebRTC session | Join guest, mute/unmute, blind/unblind, verify C++ state |
| Outbound commands affect guest | FR-5 | Requires live WebRTC session | Click Mute in dock, verify guest mic toggles |
| Clean shutdown (no CEF hang) | NFR-2 | Requires OBS process exit observation | Start room, exit OBS, verify no lingering processes |
| Thread safety under load | NFR-3 | Concurrency can't be simulated without harness | Rapid join/leave + scene switches, no crash |

---

## Validation Sign-Off

- [ ] All tasks have manual verify mapped (automated verify not feasible this phase)
- [ ] Sampling continuity: manual OBS check after every task commit
- [ ] Wave 0 covers all MISSING references — N/A (no automated infra)
- [ ] No watch-mode flags — N/A
- [ ] Feedback latency < 60s
- [ ] `nyquist_compliant: true` set in frontmatter (after planner maps task IDs)

**Approval:** pending
