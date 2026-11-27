# Ratchet

VST3 glitch FX plug-in (JUCE 9, C++20). Design: `Ratchet — VST3 Glitch FX Implementation Design.md`.

## Build

```sh
git clone --recurse-submodules https://github.com/Redhanded97/Ratchet.git
cmake --preset vs
cmake --build build/main --config Release
ctest --test-dir build/main -C Release
```

Add `-DRATCHET_BUILD_PLUGIN=OFF` to the configure step for a DSP-only build without JUCE.
For plug-in validation, put [pluginval](https://github.com/Tracktion/pluginval/releases) at `tools/pluginval/pluginval.exe`.

## License

AGPL-3.0-only (see `LICENSE`), as required by JUCE's open-source licence.
