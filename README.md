# Immersive Reading

Immersive Reading is an SKSE/CommonLibSSE-NG plugin for Skyrim VR that adds a real-time book-reading system. It detects the active book held by HIGGS, equips a proxy weapon with model of the book, generate and render text on page textures.

## Build

Configure:

```powershell
cmake --preset release
```

Core targets:

```powershell
cmake --build --preset release --target ImmersiveReading
cmake --build --preset release --target papyrus_compile
```

PageGen CLI:

```powershell
cmake --build --preset release --target PageGen_cli
```

## Outputs

- `build/release/ImmersiveReading.dll`
- `build/release/PageGen_cli.exe`
- `build/release/papyrus_pex/...`
