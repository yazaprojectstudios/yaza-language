# YAZA Language Support for VS Code

Official VS Code / Open VSX extension for the [YAZA programming language](https://yazastudios.id/). It provides `.yz` syntax highlighting, four-space block indentation, bracket pairing, snippets, Prettier-style document formatting, live compiler diagnostics, completions and hover help, document symbols, and same-file go-to-definition.

## Requirements

- VS Code 1.85 or newer (also compatible with Open VSX editors such as Cursor, Windsurf, VSCodium, and Antigravity).
- The native YAZA CLI available on your `PATH`, or configured via `yaza.executablePath`.
- Optional: set `yaza.standardLibraryPath` if the CLI cannot locate YAZA's standard library automatically.

Install the YAZA CLI:

```sh
# macOS & Linux
curl -fsSL https://yazastudios.id/install.sh | sh
```

```powershell
# Windows (PowerShell)
irm https://yazastudios.id/install.ps1 | iex
```

The extension is JavaScript that invokes the native YAZA CLI for diagnostics; it does not replace or reimplement the YAZA compiler.

## Install from VSIX

Download the packaged `.vsix` from [GitHub Releases](https://github.com/yazaprojectstudios/yaza-language/releases/latest) or `https://yazastudios.id/releases/yaza-latest.vsix`, then run:

```sh
code --install-extension yaza-language-support-1.6.4.vsix
```

Or copy this folder to:

```text
~/.vscode/extensions/yaza-language.yaza-language-support-1.6.4
```

Restart VS Code, then open a `.yz` file. For VS Code Insiders, use `~/.vscode-insiders/extensions/` instead.

To develop the extension, open `editors/vscode-yaza` as a folder and press `F5`. VS Code opens an Extension Development Host with the extension enabled.

## Editor features

- **Syntax highlighting:** full `.yz` grammar including named-field shape constructors, `@table`/`@pk`/`@unique`/`@index`/`@max`/`@default` entity attributes, bounded-width integers (`U8`–`U64`, `I8`–`I64`, `F32`), `db_*` / Query Builder intrinsics, and YazaBase SQL.
- **Format Document:** Prettier-style formatter normalizing block indentation to the configured editor tab size (default: four spaces) and removing trailing whitespace.
- **Live diagnostics:** runs `yaza check --format json` after edits, on open, and on save using a short-lived hidden `.yz` sibling file (never overwriting your source). Checks are debounced and cancelled when newer edits arrive.
- **Completions and hover:** descriptions for common YAZA keywords, attributes, and built-in types.
- **Navigation:** Outline symbols and same-file go-to-definition for functions, shapes, variants, interfaces, and API layer declarations.
- **Snippets:** type `yaza-` to browse starters, including `yaza-classify` for early-return control flow.

Compiler diagnostics report statement-level ranges using UTF-8-to-UTF-16 offset conversion when available, falling back to line-level ranges. Cross-file LSP features are shipped separately in the YAZA distribution under `tools/yaza-lsp.mjs`.

## Settings

- `yaza.executablePath`: CLI command or full executable path; defaults to `yaza`.
- `yaza.standardLibraryPath`: optional standard-library directory.
- `yaza.diagnosticsTimeoutMs`: per-check timeout in milliseconds; defaults to `30000`.

Run **YAZA: Check Current File** to request an immediate check. Use **YAZA: Show Language Output** to inspect CLI launch or diagnostic errors.

## Development check

```sh
npm test
```
