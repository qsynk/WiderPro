# Character rig follow-up

The branch starts at `873b17c` on `next`. Review only the commits above that base for the rig. See [the guide](docs/RIG.md) for the controls, benchmark, limits and commands to reproduce the pictures.

1. Profile long jumps in `Rig::at` with multiple swinging chains. The last 96 frames are cached, but a backward seek outside that window replays from the start. Add cancellable worker preparation and checkpoints while keeping out-of-order queries identical. Test scene-rate changes and whole-folder motion. The current fixed step is 1/24 second per frame in rig space.
2. Test native Windows and ARM64 builds and repeat the 20-joint benchmark on a dedicated four-core system. Verify the slowest frames and memory use on several concurrent characters. Compare page, onion, export and nested symbol pictures against direct renders across backends, especially with scaled parents and overlapping clip groups.
3. Stress thin outlines and narrow gaps in the binding mask. Improve curve refitting and feathered weight painting. Add controls for jointly editing several rotation curves, reach keys and draw-order channels. Consider paired left and right joint names for mirroring.
4. Test competing pins across branches and a moving parent. Pins currently use rig-local positions and solve consecutively. Preserve the existing file fields if introducing stage-space pins.
