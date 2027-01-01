---
title: Editor setup
description: Errors, completion and debugging for Mero in your editor.
---

## VS Code and Cursor

In VS Code, search for **Mero Language** in the extensions view, or run:

```sh
code --install-extension mero-lang.mero-lang
```

For Cursor, download `mero-lang.vsix` from the [releases page](https://github.com/zahinafsar/mero-lang/releases) and run:

```sh
cursor --install-extension mero-lang.vsix
```

It works on `.mero` files and brings:

- Highlighting
- Errors and warnings while you type
- Completion, and types when you point at a name
- Go to definition, find references and rename
- Formatting with [`mero fmt`](../command-line/#format)
- Buttons to run and [debug](../debugging/) the open file

The extension uses the `mero` on your `PATH`. Set `mero.path` in the settings if yours is somewhere else.

## Other editors

`mero lsp` is a language server. It talks over standard input and output, so any editor with support for the Language Server Protocol can use it. In Neovim 0.11 or later:

```lua
vim.filetype.add({ extension = { mero = "mero" } })
vim.lsp.config("mero", { cmd = { "mero", "lsp" }, filetypes = { "mero" } })
vim.lsp.enable("mero")
```

## Generic code

The compiler checks a generic function for the types it is used with. Until something calls it, the editor shows no errors or completion inside it.
