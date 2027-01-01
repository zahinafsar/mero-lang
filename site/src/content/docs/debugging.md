---
title: Debugging
description: Read a panic trace, and step through a program with a debugger.
---

Use a debug build, which is the default. Release builds have neither traces nor variables.

## Panic traces

A [panic](../errors/#panics) shows the line that failed, and the calls that led to it:

```text
panic: index 2 is out of bounds for length 2
  at cart.tr:5:23 in Cart.priceAt
  at cart.tr:12:17 in total
  at cart.tr:17:13
```

After an `await`, the trace starts at the async function that was running. It does not show who waits for it.

## In VS Code

With the [trust extension](../editor-setup/) and [CodeLLDB](https://marketplace.visualstudio.com/items?itemName=vadimcn.vscode-lldb), click next to a line to set a breakpoint. Then choose **Debug This File** from the run button.

## In a terminal

`lldb` on macOS and `gdb` on Linux know the lines and variables of a debug build. trust brings a file that teaches `lldb` to show strings, arrays and unions:

```sh
trust build cart.tr
lldb ./cart -o "command script import ~/.trust/lib/trust_lldb.py"
```

```text
(lldb) breakpoint set --file cart.tr --line 12
(lldb) run
(lldb) frame variable
(lldb) next
```

If you built trust from source, the file is `lib/trust_lldb.py` in the repository.

On macOS the debug information sits next to the program, in a folder such as `cart.dSYM`. Keep the two together.

The debugger shows values and steps through lines. It cannot run trust expressions.
