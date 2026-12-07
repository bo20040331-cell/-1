<!-- Single source of truth for all coding agents (Claude Code, Codex).
     CLAUDE.md only contains `@AGENTS.md`. Edit rules here, nowhere else. -->

# AURORA AI DAW — Engineering Instructions

## 1. Project Identity

Project Name: AURORA AI DAW

Product Type: Full-featured AI-native Digital Audio Workstation.

Target Platforms:
- Windows
- macOS
- iPadOS

Primary Architecture:
- C++20
- JUCE
- Tracktion Engine (pinned version; AURORA's DAW engine)
- CMake
- Python
- PyTorch
- ONNX Runtime
- FastAPI
- SQLite
- JSON

The product must support local AI inference and optional cloud AI services.

License: AGPLv3. Do not add dependencies, code or model weights whose licenses are incompatible with AGPLv3 (including non-commercial licenses). Record every dependency in docs/THIRD_PARTY_LICENSES.md.

## 2. Core Product Requirements

Build a professional digital audio workstation with:
1. Multitrack audio recording and editing.
2. MIDI editing and piano roll.
3. Audio mixing and routing.
4. Built-in audio effects.
5. Project management and recovery.
6. AI music assistant.
7. Local AI model execution.
8. Cloud AI integration.
9. Natural language DAW control.
10. Cross-platform project compatibility.

## 3. Architecture Rules

Use a modular architecture.

Separate:
- Audio Engine
- MIDI Engine
- Mixing Engine
- DSP Engine
- Plugin Host
- Project System
- Command System
- AI Integration
- User Interface
- Cloud Backend

Do not place all application logic inside the main application class.

The core audio engine must remain independent from AI services.

AI must never directly modify audio buffers or execute arbitrary code inside the real-time audio callback.

All AI operations must use validated application commands.

## 4. Real-Time Audio Requirements

Audio callbacks must:
- Avoid memory allocation.
- Avoid file I/O.
- Avoid network requests.
- Avoid blocking mutex operations.
- Avoid waiting for AI inference.
- Avoid unpredictable processing.
- Use thread-safe communication.

Use background workers for:
- Audio file loading.
- Waveform generation.
- Plugin scanning.
- AI inference.
- Cloud requests.
- Project serialization.

Support configurable sample rate and buffer size.

Handle audio device changes and interruptions safely.

## 5. Cross-Platform Requirements

**Windows:**
- Native desktop application.
- VST3 plugin hosting.
- Audio device management.

**macOS:**
- Native desktop application.
- Audio Unit and VST3 support.
- Apple Silicon optimization.

**iPadOS:**
- Touch-first user interface.
- Audio playback and editing.
- MIDI editing.
- AUv3 compatibility where supported.
- Optimized local AI inference.
- Cloud AI integration.

Do not assume desktop plugin formats are available on iPadOS.

Share core business logic and project formats across platforms.

Use platform-specific adapters where necessary.

## 6. AI Requirements

Create an AI Model Manager.

Support:
- Local inference.
- Cloud inference.
- Model registration.
- Model versioning.
- Model download.
- Model capability detection.
- Resource management.

Create an AI Agent with:
- Intent parsing.
- Task planning.
- Tool registry.
- Command validation.
- User approval.
- Execution reporting.

AI must not directly execute arbitrary C++ or Python code.

Every DAW modification must be represented by a validated command.

Support undo and redo for AI-generated changes.

## 7. Project Format

Use the .aurora project format.

Project requirements:
- JSON metadata.
- WAV audio assets.
- MIDI files.
- Plugin state.
- Automation data.
- Tempo map.
- Track routing.
- Relative file paths.
- Version migration.
- Automatic recovery.

Projects must be portable between supported platforms.

## 8. User Interface

Build a professional dark-themed DAW interface.

Main workspaces:
- Arrange
- Compose
- Mix
- AI Studio

**Desktop:**
- Efficient mouse and keyboard workflow.
- Resizable panels.
- Multitrack timeline.

**iPad:**
- Touch-first interaction.
- Large controls.
- Responsive layouts.
- Gesture support.
- Optimized screen space.

Prioritize usability, consistency and visual quality.

## 9. Development Rules

Never generate the entire application in one step.

Develop one independently testable module at a time.

For every development stage:
1. Inspect the existing code.
2. Understand dependencies.
3. Create an implementation plan.
4. Implement the smallest working feature.
5. Compile the application.
6. Run relevant tests.
7. Fix errors.
8. Update documentation.
9. Report actual results.

Do not claim that a feature works without testing it.

Do not silently replace existing architecture.

Do not delete working functionality to make a new feature compile.

Do not create unnecessary placeholder files.

Do not leave critical functionality as TODO while claiming completion.

Use meaningful class names, clear interfaces and consistent coding standards.

## 10. Required Documentation

Maintain the following (create each file when its milestone starts; do not add empty placeholders):
- README.md
- AGENTS.md
- docs/ARCHITECTURE.md
- docs/ROADMAP.md
- docs/BUILD_WINDOWS.md
- docs/BUILD_MACOS.md
- docs/BUILD_IPADOS.md
- docs/AUDIO_ENGINE.md
- docs/MIDI_ENGINE.md
- docs/AI_AGENT.md
- docs/PROJECT_FORMAT.md
- docs/THIRD_PARTY_LICENSES.md

Update documentation whenever architecture changes.

## 11. Completion Criteria

A module is complete only when:
- Its code compiles.
- Its tests pass.
- Its interfaces are documented.
- Its dependencies are clear.
- Its integration behavior is verified.

The final goal is a functional, maintainable and extensible professional AI DAW, not merely a visual prototype.

## 12. Tracktion Engine Rules

- Tracktion Engine provides the DAW engine: Edit model, tracks/clips, tempo, playback/recording, bounce, plugin hosting, automation, PDC, undo. Do not re-implement what it already provides.
- Only `apps/desktop/Source/EngineHost` (and later wrappers under `core/`) may create a `tracktion::Engine`. There is exactly one engine per process.
- Do not modify Tracktion or JUCE sources. If a change is unavoidable, fork, pin the fork's commit, and record the difference in docs/THIRD_PARTY_LICENSES.md.
- AURORA's Command API is the only way UI and AI modify the project; commands translate to Tracktion Edit operations so undo stays consistent.
- Dependency versions are pinned in `cmake/AuroraDependencies.cmake` (tag or full commit hash, never a branch). Upgrading a dependency is its own PR.

## 13. Repository Layout and Build

```
CMakeLists.txt / CMakePresets.json   build entry points
cmake/                               dependency pins, warning flags
apps/desktop/                        JUCE GUI app (AURORA.exe)
core/<module>/                       C++ modules; plain C++ where possible so they test fast
tests/                               Catch2 unit tests (mirrors core/)
docs/                                architecture, roadmap, build guides, licenses
.github/workflows/                   CI
```

Commands (Windows, from a "Developer PowerShell for VS"):

```
cmake --preset windows-msvc
cmake --build --preset windows-release
ctest --preset windows-release
build/windows-msvc/apps/desktop/AuroraDesktop_artefacts/Release/AURORA.exe --smoke-test
```

`linux-dev` preset exists only so cloud agents can compile and run tests. Linux is not a product platform.

## 14. Verification Honesty

- The only real verification platform today is the developer's Windows PC. There is no Mac.
- CI proves that code builds and tests pass on a Windows runner. It does not prove that the UI looks or behaves right. Never write "verified on Windows" unless the developer did it on their machine.
- macOS/iPadOS may only be described as "builds in CI" once a CI job does that. Never claim device testing.

## 15. Workflow: One Implementer, Three Reviewers

- Implementer: Claude Code. One branch and one PR per task. A task fits in 1–2 weeks of ~10 h/week.
- Reviewers, in order (a reviewer starts only after the previous one passes):
  1. **Codex 1 – Correctness**: builds, tests pass, logic errors, edge cases, test coverage.
  2. **Codex 2 – Architecture & real-time safety**: AGENTS.md rules; no allocation/I/O/locks on the audio thread; all changes through the Command API; undo consistency; module boundaries; Tracktion wrapper layer.
  3. **Codex 3 – Integration & docs**: nothing existing broke; docs and ROADMAP updated; third-party licenses recorded; the PR report is truthful.
- Each reviewer writes one PR comment in this format, and reads the previous reviewers' comments first without re-checking their confirmed items:

```
Reviewer: Codex <n> – <focus>
Verdict: PASS | CHANGES REQUESTED
Issues:
- ...
Confirmed:
- ...
```

- Reviewers report issues; they do not push code. On CHANGES REQUESTED, the implementer fixes and the relay restarts at that reviewer.
- Small changes (docs, a single function) need only Codex 1. Milestone-closing PRs and anything touching the audio thread or the Command API need all three.
- The developer accepts each milestone by building, launching and using it on Windows.

## Code Review Rules

These rules are for Codex code review on GitHub (`@codex review`). Run the relay as three separate comments, one per reviewer, each starting only after the previous review is posted with no blocking issue:

1. `@codex review for correctness (Codex 1, AGENTS.md §15)`
2. `@codex review for architecture and real-time safety (Codex 2, AGENTS.md §15)`
3. `@codex review for integration and docs (Codex 3, AGENTS.md §15)`

When reviewing:
- Check only your relay focus from §15; do not repeat items earlier reviewers already confirmed.
- Treat as blocking (P0/P1): build breaks, failing or missing tests for new logic, anything that allocates, locks, does I/O or waits on the audio thread, project changes that bypass the Command API, more than one `tracktion::Engine`, unpinned dependency versions, dependencies missing from docs/THIRD_PARTY_LICENSES.md or incompatible with AGPLv3, and any claim of Windows/macOS/iPadOS verification that §14 does not allow.
- Do not ask for features from later milestones (see docs/ROADMAP.md).
- Report in the §15 format (Reviewer / Verdict / Issues / Confirmed).
