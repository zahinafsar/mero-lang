---
title: Editor setup
description: Get completion and highlighting for trust files.
---

trust has no editor extension of its own yet. Its files end in `.ts`, so your editor's TypeScript support can highlight and complete them. The sized number types and the library need a small declaration file.

If you used the install script, copy it into your project:

```sh
cp ~/.trust/lib/trust.d.ts .
```

If you built from source, it is `lib/trust.d.ts` in the repository.

Then add a `tsconfig.json` next to it:

```json
{
  "compilerOptions": {
    "target": "ES2022",
    "strict": true,
    "noEmit": true,
    "moduleDetection": "force"
  },
  "include": ["."]
}
```

## What the editor cannot see

The declaration file tells the editor that every sized type is a plain `number`. It will not warn about a missing conversion or a literal that is too large. The trust compiler reports both when you build.

Editors also do not know `defer` and `using` with strings and arrays, so they mark them as errors. The compiler accepts them.
