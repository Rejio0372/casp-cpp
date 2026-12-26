# CASP C++17 Information Engine (`casp-cpp`)

A zero-dependency **C++17** static library and CLI implementing **CASP/1.0 (CueAI State Protocol)** — a deterministic geometric and event-log information processing engine for nine-ball, Chinese eight-ball, and snooker.

*零第三方依赖的 C++17 球台信息处理引擎与命令行工具：实现严格 JSON 解析、球体遮挡与首触角区间划分、Ghost-ball 候选筛选及事件日志规则摘要。*

---

## Core Capabilities

- **Self-contained strict JSON engine** (`include/casp/json.hpp`): deterministic parser/writer with 8 MiB size cap, 64-level nesting limit, duplicate-key rejection, Unicode escape decoding, and finite-number validation.
- **State validation** (`src/core.cpp`): parses `environment`, `balls`, `rules`, `game_state`, and `decision` in SI units (meters / radians), validating identities, bounds, overlaps, and rule variants.
- **Static geometry (S2 / S3)**:
  - Pairwise ball center distances, surface gaps, and contact detection (`1e-6 m` tolerance).
  - Unobstructed first-contact angular interval partitioning around expanded collision circles and table cushions, including partial occlusions and disjoint intervals.
  - Straight-line center-pocket ghost-ball candidate generation with obstacle and cut-angle screening.
- **Dynamic summary (D2)**: analyzes supplied `event_log` sequences to report first cue-ball contacts (including simultaneous hits), cushion/pocket events, scratches, off-table balls, and preliminary normal-shot checks.
- **Player bridge** (`src/player_bridge.cpp`, `casp-player-bridge`): translates archived `billiards/1.0` observation/session payloads into `casp/1.0` contracts.

## Scope & Deliberate Limits

`casp-cpp` is strictly an **information and geometric analysis library**, not a rigid-body physics simulator or autonomous stroke optimizer. Spin, cloth slip, throw, cushion restitution, and trajectory integration belong to external simulators supplying `event_log`.

## Build & Test

Requires CMake 3.16+ and any C++17 compiler (MSVC, Clang, or GCC).

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

### CLI Usage

```bash
# Run CASP/1.0 geometric & state analysis on an example fixture
./build/casp-analyze examples/nine_ball.json

# Convert a player protocol session + observation pair
./build/casp-player-bridge \
  docs/protocol-reference/examples.session.json \
  docs/protocol-reference/examples.observation.json \
  examples/player_bridge_config.json
```

## Layout

```text
casp-cpp/
├── CMakeLists.txt
├── include/casp/         # Public headers (core.hpp, json.hpp, player_bridge.hpp)
├── src/                  # Library & CLI sources (casp-analyze, casp-player-bridge)
├── tests/                # Unit, geometry oracle, and player-bridge CTest suites
├── examples/             # Sample fixtures and geometric regression inputs
└── docs/                 # Protocol specs, information-element catalogue, JSON schemas
```
