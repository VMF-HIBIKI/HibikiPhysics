# Free rigid bodies in a multi-World scene

**English** | [简体中文](free-rigid-worlds.zh-CN.md)

`CompileFreeRigidScene` copies one `FreeRigidWorldConfig` per World in index order. Each body has a fixed mass, local center of mass (COM), body-frame inertia about the COM, gravity and Newton budget. Construct the initial state from the world COM pose, world linear velocity and world angular velocity. For a modeling origin at x and active rotation R, the COM position is x + R · localCOM. Both `ReadState(i).mPositions[0]` and `ReadFreeRigidState(scene, i).GetComPose().GetPosition()` return the accepted COM position, including at time zero. The latter API also exposes the orientation, linear velocity and discrete angular velocity. [Installed example](../../examples/install-consumer/FreeRigidWorlds.cpp)

Enable the desired components of world force (N, excluding gravity) and world torque about the COM (N·m) in `RuntimeConfig`. Submit each component at a boundary and check its `InputResult`. A legal submission replaces the pending value for that component. The last accepted step consumes all pending inputs for its World. To maintain a constant load, submit it again at the next boundary. Unset components are zero. Skipping a World, requesting its current time or rejecting a step retains its pending values.

One selected World runs one `SolveFreeRigidStep` for its actual duration. On numerical rejection, the report identifies the operation, stable error code, starting time and accepted step count. The pose, velocities and clock retain their previous values. Other successful Worlds in that batch advance. Callers can retry the rejected World with its pending load or replace individual components before retrying. Calls on the same scene must be serialized.

## Replay and measurements

The regression uses eight independently compiled one-World scenes as references for three eight-World scenes. The schedulers are sequential and work stealing with one and four total executors, including the caller. All six channels are enabled. Every scene receives the same deterministic boundary submissions for its physical World index. The 128 requests include ordered full batches, ordered subsets `{2, 0}`, mixed acceptance and rejection, and a final advance to 2 s from different clocks. The test compares the report order, times, counts and diagnostics and reads both COM getters after each request. [World definitions, loads and request order](../../tests/dynamics/FreeRigidSceneTests.cpp)

At every round, the test also compares the binary64 bit patterns of each batch World against its isolated reference. It checks the raw XYZW quaternion, both COM readouts, linear velocity, body and world angular velocity, and time, including the sign of zero. For each state quantity, take the maximum absolute component difference across all Worlds and boundaries. For orientations take the smaller of the two errors for q and −q. In each of the five Windows presets, COM (m), orientation (unit quaternion), world linear velocity (m/s), and body and world angular velocity (rad/s) all had maximum error **0** for each scheduler, against a limit of 1e−15. The first observation tied for each maximum was World 0, round 0. Each scheduler processed 832 selected requests, including ten expected rejections in World 0. All eight Worlds finished at 2 s. These measurements compare executions of the same binary. [Measured results and replay parameters](free-rigid-worlds-results.json)

Three independent rollback tests start from a stationary unit sphere. At zero iteration budget, replacing the failed torque with zero retains the pending force. For a 4.5 N·m axial torque at h = 1 s with zero backtrack and damping budgets, the line search rejects the step. A retry at 1/64 s accepts the original torque, and the following step matches a zero-torque solve. A step of 1e−200 s fails during preparation after an empty advance, and the subsequent normal step consumes the preserved force. The tests compare all components at the rejected boundary and the accepted retry. The recorded data also includes the M2-a finite-difference, analytic trajectory and RK4 refinement measurements. [Kernel reference experiments](../../tests/dynamics/FreeRigidTrajectoryTests.cpp)

From a prepared Windows checkout, run the following commands in PowerShell. The verification script writes per-preset build, test, install and independent consumer logs under `artifacts/environment`. The final command records solver properties and every selected replay result (round, World, committed time, accepted count, outcome) in GTest XML.

```powershell
./scripts/environment/VerifyCpp.ps1 -Presets @('windows-debug','windows-relwithdebinfo','windows-release','windows-asan','windows-msvc')
python scripts/environment/check_example_types.py
./scripts/dev.ps1 check
./build/windows-debug/tests/dynamics/hibiki_free_rigid_tests.exe --gtest_output=xml:artifacts/environment/m2b-dynamics.xml
```
