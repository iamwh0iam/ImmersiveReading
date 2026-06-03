# pagegen_cli

`pagegen_cli` is a standalone command-line renderer for the Immersive Reading
page generation pipeline. It reads UTF-8 book text, applies the PageGen INI
layout/render settings, paginates the content, composites it over configured
left/right base page textures, and writes one output image per generated page.

## Usage

```text
PageGen_cli <path-to-bookText.txt> [pagegen.ini] [output_dir_override] [--png] [--mode=book|note] [--spell]
```

Arguments:

- `<path-to-bookText.txt>`: UTF-8 source text to render.
- `[pagegen.ini]`: optional config path. If omitted, the tool loads
  `pagegen.ini` from the executable directory.
- `[output_dir_override]`: optional output directory override for the config
  `outputDir` value.

Flags:

- `--png` or `--format=png`: write PNG files instead of DDS files. The output
  pattern extension is normalized to `.png`.
- `--mode=book|note`: select the `[PageGenBook]` or `[PageGenNote]` override
  section. Without this flag, `mode=book|note` from `[PageGen]` is used.
- `--spell`: convert Read The Spell Incantation single-line input into the
  internal spell page template before rendering.

## How it works

The CLI is a thin wrapper around the shared `ir::pagegen` rendering code used by
the runtime plugin:

1. Loads `pagegen.ini` with `LoadPageGenConfigFromIni()` and merges `[PageGen]`
   with the selected mode section (`[PageGenBook]` or `[PageGenNote]`).
2. Loads the source text as UTF-8. With `--spell`, the input is converted to the
   spell template via `BuildSpellTemplateFromRawLine()`.
3. Parses Skyrim book markup into internal section blocks with
   `ParseVanillaBookSections()`, including font runs, title/author blocks,
   inline images, and spell-specific styles.
4. Paginates sections with `PaginateSectionsToPages()` using the configured page
   size, margins, font metrics, spacing, and image layout rules.
5. Renders each page to an RGBA surface with `RenderPageOverSurface()`.
6. Alpha-composites the rendered page over the configured left/right base page
   texture with `AlphaBlendOver()`.
7. Writes the final page image as DDS or PNG and logs diagnostics to
   `pagegen_cli.log`.

## Implementation notes

- Text layout and glyph rendering use Windows DirectWrite. The renderer creates
  isolated font collections for configured `.ttf` files and falls back to the
  system font collection when needed.
- Raster rendering uses Direct2D over WIC bitmaps, then converts the result back
  to the tool's internal RGBA buffer.
- Base DDS textures and DDS output encoding use DirectXTex. PNG output and
  non-DDS inline image decoding use WIC.
- Inline `img://` resources are resolved from `dataDir`; CLI-only
  `Textures\Interface\Books` resources can be resolved through
  `InterfaceResourcesPath`.
- Optional handwriting/noise settings are applied during rendering through
  deterministic jitter and edge variation, controlled by the INI values.
- If `multithread=1`, page rendering/compositing work can be distributed across
  worker threads before output files are written.

## Configuration

The config file is a UTF-8 INI file. `[PageGen]` contains shared settings such
as resource paths, output options, compression, font files, debug borders, and
multithreading. `[PageGenBook]` and `[PageGenNote]` override layout settings for
book and note rendering modes.

Important keys:

- `dataDir`: base path used to resolve `img://` textures.
- `InterfaceResourcesPath`: CLI resource base for
  `Textures\Interface\Books` images.
- `basePagePath` or `baseLeftPath`/`baseRightPath`: base page texture inputs.
- `outputDir`, `outputPattern`, `outputIndexBase`: output location and naming.
- `compression`, `alpha`, `mips`: DDS encoding options.
- `pageWidth`, `pageHeight`, margins, font size, spacing, font color, edge
  noise, and handwriting settings: page layout and text rendering controls.

Additional sections configure specialized text styles:

- `[PageGenBookTitle]`
- `[PageGenBookAuthor]`
- `[PageGenSpellTitle]`
- `[PageGenSpellIncantation]`
- `[PageGenSpellIncantationScript]`

## Output

The tool creates the output directory if needed, writes generated pages using
`outputPattern`, and writes `pagegen_cli.log` next to the generated images. DDS
output supports `bc7`, `bc3`, `bc1`, and `rgba8` compression modes.
