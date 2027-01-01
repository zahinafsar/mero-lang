---
title: Editor setup
description: Errors, completion and debugging for trust in your editor.
---

## VS Code and Cursor

In VS Code, search for **Trust Language** in the extensions view, or run:

```sh
code --install-extension trust-lang.trust-lang
```

For Cursor, download `trust-lang.vsix` from the [releases page](https://github.com/zahinafsar/trust-lang/releases) and run:

```sh
cursor --install-extension trust-lang.vsix
```

It works on `.tr` files and brings:

- Highlighting
- Errors and warnings while you type
- Completion, and types when you point at a name
- Go to definition, find references and rename
- Formatting with [`trust fmt`](../command-line/#format)
- Buttons to run and [debug](../debugging/) the open file

The extension uses the `trust` on your `PATH`. Set `trust.path` in the settings if yours is somewhere else.

## Other editors

`trust lsp` is a language server. It talks over standard input and output, so any editor with support for the Language Server Protocol can use it. In Neovim 0.11 or later:

```lua
vim.filetype.add({ extension = { tr = "trust" } })
vim.lsp.config("trust", { cmd = { "trust", "lsp" }, filetypes = { "trust" } })
vim.lsp.enable("trust")
```

## Generic code

The compiler checks a generic function for the types it is used with. Until something calls it, the editor shows no errors or completion inside it.
