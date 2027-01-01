import { writeFileSync } from "node:fs";

const points = [];
for (let point = 128; point < 0x110000; point++) {
  if (point < 0xd800 || point > 0xdfff) {
    points.push(point);
  }
}

const split = (text) => [...text].map((letter) => letter.codePointAt(0));

function caseRanges(convert) {
  const ranges = [];
  for (const point of points) {
    const changed = split(convert(String.fromCodePoint(point)));
    if (changed.length !== 1 || changed[0] === point) {
      continue;
    }
    const offset = changed[0] - point;
    const last = ranges.at(-1);
    if (last !== undefined && last.offset === offset) {
      const step = point - last.end;
      if (last.step === step || (last.start === last.end && step <= 2)) {
        last.end = point;
        last.step = step;
        continue;
      }
    }
    ranges.push({ start: point, end: point, offset, step: 1 });
  }
  return ranges.map((range) => `{${range.start}, ${range.end}, ${range.offset}, ${range.step}}`);
}

function specialCases() {
  const result = [];
  for (const point of points) {
    const changed = split(String.fromCodePoint(point).toUpperCase());
    if (changed.length > 1) {
      result.push(`{${point}, {${changed.join(", ")}}}`);
    }
  }
  return result;
}

function decompositions(form, skipped) {
  const result = [];
  const values = [];
  for (const point of points) {
    if (point >= 0xac00 && point <= 0xd7a3) {
      continue;
    }
    const letter = String.fromCodePoint(point);
    const changed = letter.normalize(form);
    if (changed === letter || changed === skipped(letter)) {
      continue;
    }
    const parts = split(changed);
    result.push(`{${point}, ${values.length}, ${parts.length}}`);
    values.push(...parts);
  }
  return { result, values };
}

function compositions() {
  const result = [];
  for (const point of points) {
    if (point >= 0xac00 && point <= 0xd7a3) {
      continue;
    }
    const letter = String.fromCodePoint(point);
    const parts = split(letter.normalize("NFD"));
    if (parts.length < 2 || letter.normalize("NFC") !== letter) {
      continue;
    }
    const first = split(String.fromCodePoint(...parts.slice(0, -1)).normalize("NFC"));
    if (first.length === 1) {
      result.push([first[0], parts.at(-1), point]);
    }
  }
  result.sort((left, right) => left[0] - right[0] || left[1] - right[1]);
  return result.map((entry) => `{${entry.join(", ")}}`);
}

function combiningClasses() {
  const marks = points.filter((point) => /\p{M}/u.test(String.fromCodePoint(point)));
  const known = [
    [1, 0x334], [6, 0x16ff0], [7, 0x93c], [8, 0x3099], [9, 0x94d], [10, 0x5b0], [11, 0x5b1], [12, 0x5b2], [13, 0x5b3],
    [14, 0x5b4], [15, 0x5b5], [16, 0x5b6], [17, 0x5b7], [18, 0x5b8], [19, 0x5b9], [20, 0x5bb], [21, 0x5bc],
    [22, 0x5bd], [23, 0x5bf], [24, 0x5c1], [25, 0x5c2], [26, 0xfb1e], [27, 0x64b], [28, 0x64c], [29, 0x64d],
    [30, 0x64e], [31, 0x64f], [32, 0x650], [33, 0x651], [34, 0x652], [35, 0x670], [36, 0x711], [84, 0xc55],
    [91, 0xc56], [103, 0xe38], [107, 0xe48], [118, 0xeb8], [122, 0xec8], [129, 0xf71], [130, 0xf72], [132, 0xf74],
    [202, 0x321], [214, 0x1dce], [216, 0x31b], [218, 0x302a], [220, 0x316], [222, 0x59a], [224, 0x302e],
    [226, 0x1d16d], [228, 0x5ae], [230, 0x300], [232, 0x315], [233, 0x35c], [234, 0x35d], [240, 0x345],
  ];
  const swaps = (left, right) => {
    const text = String.fromCodePoint(left, right);
    return text.normalize("NFD") !== text;
  };
  const result = [];
  for (const mark of marks) {
    const letter = String.fromCodePoint(mark);
    if (letter.normalize("NFD") !== letter) {
      continue;
    }
    for (const [order, sample] of known) {
      const isSame = mark === sample || (!swaps(mark, sample) && !swaps(sample, mark));
      const isMark = swaps(0x345, mark) || swaps(mark, 0x334);
      if (isSame && isMark) {
        const last = result.at(-1);
        if (last !== undefined && last[1] === mark - 1 && last[2] === order) {
          last[1] = mark;
        } else {
          result.push([mark, mark, order]);
        }
        break;
      }
    }
  }
  return result.map((entry) => `{${entry.join(", ")}}`);
}

function sortingWeights() {
  const blocks = [
    [0x20, 0x5ff], [0x600, 0x6ff], [0x900, 0x9ff], [0xe00, 0xe7f], [0x10d0, 0x10ff], [0x2000, 0x22ff], [0x2500, 0x26ff],
    [0x3000, 0x30ff],
  ];
  const full = new Intl.Collator("en");
  const accent = new Intl.Collator("en", { sensitivity: "accent" });
  const base = new Intl.Collator("en", { sensitivity: "base" });
  const letters = [];
  const marks = [];
  for (const [start, end] of blocks) {
    for (let point = start; point <= end; point++) {
      const letter = String.fromCodePoint(point);
      if (!/\p{Assigned}/u.test(letter) || letter.normalize("NFD") !== letter) {
        continue;
      }
      if (base.compare(`a${letter}`, "a") !== 0) {
        letters.push(letter);
      } else if (full.compare(`a${letter}`, "a") !== 0) {
        marks.push(letter);
      }
    }
  }
  const singles = [];
  const expansions = [];
  for (const letter of letters) {
    const plain = letter.normalize("NFKD");
    const candidates = { ß: "ss", æ: "ae", Æ: "AE", œ: "oe", Œ: "OE", þ: "th", ĳ: "ij" };
    const parts = candidates[letter] ?? plain;
    if ([...parts].length > 1 && base.compare(parts, letter) === 0) {
      expansions.push([letter.codePointAt(0), split(parts)]);
    } else {
      singles.push(letter);
    }
  }
  singles.sort((left, right) => full.compare(left, right) || left.codePointAt(0) - right.codePointAt(0));
  marks.sort((left, right) => full.compare(`a${left}`, `a${right}`));
  const weights = new Map();
  let primary = 1;
  let secondary = 0;
  let tertiary = 0;
  singles.forEach((letter, index) => {
    if (index > 0) {
      const before = singles[index - 1];
      if (base.compare(before, letter) !== 0) {
        primary++;
        secondary = 0;
        tertiary = 0;
      } else if (accent.compare(before, letter) !== 0) {
        secondary++;
        tertiary = 0;
      } else if (full.compare(before, letter) !== 0) {
        tertiary++;
      }
    }
    weights.set(letter.codePointAt(0), [primary, secondary, tertiary]);
  });
  let order = 0;
  marks.forEach((mark, index) => {
    if (index === 0 || full.compare(`a${marks[index - 1]}`, `a${mark}`) !== 0) {
      order++;
    }
    weights.set(mark.codePointAt(0), [0, order + 20, 0]);
  });
  const entries = [...weights].sort((left, right) => left[0] - right[0]);
  return {
    weights: entries.map(([point, weight]) => `{${point}, ${weight[0]}, ${weight[1]}, ${weight[2]}}`),
    expansions: expansions.map(([point, parts]) => `{${point}, {${parts.join(", ")}}}`),
    digit: weights.get(48)[0],
    highest: primary,
  };
}

function table(type, name, entries) {
  const lines = [];
  let line = "   ";
  for (const entry of entries) {
    if (line.length + String(entry).length > 115) {
      lines.push(line);
      line = "   ";
    }
    line += ` ${entry},`;
  }
  lines.push(line);
  return `constexpr ${type} ${name}[] = {\n${lines.join("\n")}\n};\n`;
}

const plain = decompositions("NFD", () => undefined);
const sorting = sortingWeights();
const output = [
  table("CaseRange", "upperRanges", caseRanges((letter) => letter.toUpperCase())),
  table("CaseRange", "lowerRanges", caseRanges((letter) => letter.toLowerCase())),
  table("Expansion", "upperExpansions", specialCases()),
  table("Decomposition", "decompositions", plain.result),
  table("char32_t", "decomposedLetters", plain.values),
  table("Composition", "compositions", compositions()),
  table("MarkRange", "markRanges", combiningClasses()),
  table("Weight", "sortingWeights", sorting.weights),
  table("Expansion", "sortingExpansions", sorting.expansions),
  `constexpr uint32_t digitWeight = ${sorting.digit};\nconstexpr uint32_t highestWeight = ${sorting.highest};\n`,
].join("\n");
writeFileSync(new URL("letters.inc", import.meta.url), output);
