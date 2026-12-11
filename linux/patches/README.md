SDK patches: setup-linux.py applies every sdk-*.patch here on top of the pinned ShiftGlue SDK
(e9dcdc1b). The Windows build needs them too: see mods/lens-effects/README.md.

- sdk-0001-lens-effects.patch: the lens effects mod's renderer side (mods/lens-effects): barrel
  distortion and horizontal streaks from bright pixels in the Vulkan presenter
  (src/ui/vulkan/vulkan_presenter_lens.cpp, src/ui/shaders/lens_*.cs.glsl and their SPIR-V headers,
  made with glslangValidator -S comp -V --target-env vulkan1.0 --vn lens_<name>_cs).

The fiber fix (PORTING.md, bug 4) is in the SDK since e9dcdc1b (i2kiselev/shiftglue-sdk#13).
