---
title: Contributing
description: Build the compiler, run the tests and publish a release.
---

The compiler is written in C++ with a hand-written parser, and uses LLVM to generate code. [Build it from source](../installation/#build-from-source) first.

## Run the tests

```sh
make test
```

Run only some of them by name:

```sh
make test FILTER=errors/const
```

| Folder | Checks |
|---|---|
| `test/behavior` | Programs with expected output, in every build mode |
| `test/errors` | The position and message of each compile error |
| `test/safety` | Panics, leak reports, and what each build mode does |
| `test/cli` | Options, output files and exit codes |

If a behavior case imports other files, they sit in a folder with the same name as the case.

GitHub runs the suite for every pull request and every push to `main`.

## Publish a release

Change the number in the `VERSION` file and push it to `main`. GitHub builds the compiler with LLVM included, runs the tests, creates the tag and publishes the download. Pushes that do not change the version release nothing.

Before 1.0, raise the last number for fixes (`0.1.1`) and the middle one for new features or breaking changes (`0.2.0`). A version with a suffix, such as `0.2.0-beta.1`, is published as a prerelease. The install script skips prereleases unless you name one.

## Work on this website

The site is in the `site` folder and needs Node 24:

```sh
cd site
npm install
npm run dev
```
