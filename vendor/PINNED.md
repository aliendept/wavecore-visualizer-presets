# Local dependencies

- Put [projectM](https://github.com/projectM-visualizer/projectm/tree/4967dc003e5206d7df3ff447287f7609c47d2343) in vendor/projectm and [projectM-eval](https://github.com/projectM-visualizer/projectm-eval/tree/e8c311e86f4d8c082e96e02b6a33525034eee6d4) in vendor/projectm/vendor/projectm-eval.
- Put [Cream of the Crop](https://github.com/projectM-visualizer/presets-cream-of-the-crop/tree/0180df21f5e0bd39b9060cc5de420ed2f1f9e509) in vendor/pack. Record its full commit hash on one line in vendor/pack.commit.
- Put the [MilkDrop texture pack](https://github.com/projectM-visualizer/presets-milkdrop-texture-pack/tree/b6e461010ffbb78939d5b3c2248bb98af77411c3) in vendor/textures.
- The local build used libwebp.7.dylib and libsharpyuv.0.dylib from IINA's Contents/Frameworks, copied into vendor/webp-local. WEBP_LIBRARY can point to a different local installation of libwebp 1.6.0 with an arm64 slice.
- Run tools/preview-renderer/build.sh with CMake 3.21 or newer and an installed Xcode toolchain. The build script modifies the vendored projectM source to advance time in 1/60-second steps and draw to the caller's framebuffer.
- Run tools/preview-renderer/render.py --pilot for the 30-image review, then tools/preview-renderer/render.py for the full pack. Existing WebP cards are decoded and checked for dimensions before reuse. The pilot results and diagnostic log are kept in vendor/.
