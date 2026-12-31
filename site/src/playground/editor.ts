import {
  autocompletion,
  closeBrackets,
  closeBracketsKeymap,
  completeFromList,
  completionKeymap,
  ifNotIn,
} from "@codemirror/autocomplete";
import { defaultKeymap, history, historyKeymap, indentWithTab } from "@codemirror/commands";
import { javascript, typescriptLanguage } from "@codemirror/lang-javascript";
import {
  bracketMatching,
  codeFolding,
  foldGutter,
  foldKeymap,
  HighlightStyle,
  indentOnInput,
  syntaxHighlighting,
  syntaxTree,
} from "@codemirror/language";
import { setDiagnostics } from "@codemirror/lint";
import { highlightSelectionMatches, search, searchKeymap } from "@codemirror/search";
import { EditorState, type StateEffect } from "@codemirror/state";
import {
  crosshairCursor,
  Decoration,
  type DecorationSet,
  drawSelection,
  dropCursor,
  EditorView,
  highlightActiveLine,
  highlightActiveLineGutter,
  keymap,
  lineNumbers,
  MatchDecorator,
  rectangularSelection,
  ViewPlugin,
  type ViewUpdate,
} from "@codemirror/view";
import { tags } from "@lezer/highlight";
import trustTypes from "../../../lib/trust.d.ts?raw";

const colors = HighlightStyle.define([
  { tag: [tags.keyword, tags.operator, tags.modifier], color: "#f97583" },
  { tag: tags.derefOperator, color: "#e8e8e8" },
  { tag: [tags.string, tags.special(tags.string)], color: "#9ecbff" },
  { tag: [tags.number, tags.bool, tags.null, tags.self, tags.escape], color: "#79b8ff" },
  {
    tag: [tags.function(tags.variableName), tags.function(tags.propertyName), tags.typeName, tags.className],
    color: "#b392f0",
  },
  { tag: tags.comment, color: "#8f98a3" },
]);

const theme = EditorView.theme(
  {
    "&": { height: "100%", backgroundColor: "transparent", color: "#e8e8e8" },
    "&.cm-focused": { outline: "none" },
    ".cm-scroller": { fontFamily: "var(--mono)", fontSize: "var(--code-size)", lineHeight: "var(--code-line)" },
    ".cm-content": { caretColor: "var(--brand)", padding: "10px 0" },
    ".cm-line": {
      padding: "0 16px 0 6px",
      backgroundImage: "repeating-linear-gradient(to right, #363636 0 1px, transparent 1px 2ch)",
      backgroundOrigin: "content-box",
      backgroundRepeat: "no-repeat",
      backgroundSize: "calc(var(--indent, 0) * 2ch) 100%",
    },
    ".cm-cursor": { borderLeft: "2px solid var(--brand)" },
    ".cm-gutters": { backgroundColor: "var(--ide)", border: "0", color: "#8c8c8c" },
    ".cm-lineNumbers": { width: "var(--code-numbers)" },
    ".cm-lineNumbers .cm-gutterElement": { minWidth: "0", padding: "0" },
    ".cm-foldGutter": { width: "var(--code-fold)" },
    ".cm-foldGutter .cm-gutterElement": { display: "grid", placeItems: "center", cursor: "pointer" },
    ".cm-foldGutter svg": { display: "block" },
    ".cm-foldGutter .is-open": { opacity: "0", transform: "rotate(90deg)", transition: "opacity 120ms" },
    ".cm-gutters:hover .is-open": { opacity: "1" },
    ".cm-foldPlaceholder": {
      margin: "0 4px",
      padding: "0 6px",
      border: "0",
      backgroundColor: "#3a3a3a",
      color: "#ababab",
    },
    ".cm-activeLine": { backgroundColor: "rgb(255 255 255 / 4%)" },
    ".cm-activeLineGutter": { backgroundColor: "transparent", color: "#e8e8e8" },
    "&.cm-focused > .cm-scroller > .cm-selectionLayer .cm-selectionBackground, .cm-selectionBackground": {
      backgroundColor: "rgb(from var(--brand) r g b / 25%)",
    },
    ".cm-selectionMatch": { backgroundColor: "rgb(from var(--brand) r g b / 14%)" },
    "&.cm-focused .cm-matchingBracket": {
      backgroundColor: "rgb(from var(--brand) r g b / 16%)",
      outline: "1px solid rgb(from var(--brand) r g b / 45%)",
    },
    ".cm-searchMatch": { backgroundColor: "rgb(from var(--brand) r g b / 22%)", outline: "1px solid rgb(from var(--brand) r g b / 40%)" },
    ".cm-searchMatch-selected": { backgroundColor: "rgb(from var(--brand) r g b / 50%)" },
    ".cm-trust-keyword, .cm-trust-keyword span": { color: "#f97583" },
    ".cm-tooltip": {
      overflow: "hidden",
      border: "1px solid #454545",
      borderRadius: "6px",
      backgroundColor: "#262626",
      boxShadow: "0 8px 24px rgb(0 0 0 / 45%)",
      color: "#e8e8e8",
    },
    ".cm-tooltip.cm-tooltip-autocomplete > ul": { maxHeight: "15rem", padding: "4px", fontFamily: "var(--mono)" },
    ".cm-tooltip.cm-tooltip-autocomplete > ul > li": { padding: "3px 10px", borderRadius: "4px", fontSize: "13px" },
    ".cm-tooltip.cm-tooltip-autocomplete > ul > li[aria-selected]": { backgroundColor: "color-mix(in srgb, var(--brand) 25%, #181818)", color: "#ffffff" },
    ".cm-completionMatchedText": { color: "var(--brand)", textDecoration: "none" },
    ".cm-completionDetail": { color: "#a0a0a0", fontStyle: "normal" },
    ".cm-diagnostic": { padding: "8px 12px", fontFamily: "var(--mono)", fontSize: "13px" },
    ".cm-diagnostic-error": { borderLeft: "3px solid #f97583" },
    ".cm-panels": { backgroundColor: "#262626", color: "#e8e8e8" },
    ".cm-panels-top": { borderBottom: "1px solid #363636" },
    ".cm-panel.cm-search": { padding: "8px 36px 8px 12px", fontSize: "13px" },
    ".cm-panel.cm-search label": { fontSize: "12px" },
    ".cm-panel.cm-search input[type=checkbox]": { accentColor: "var(--brand)" },
    ".cm-panel.cm-search [name=close]": { top: "8px", right: "12px", color: "#ababab", fontSize: "18px" },
    ".cm-textfield": {
      padding: "4px 8px",
      border: "1px solid #454545",
      borderRadius: "4px",
      backgroundColor: "#181818",
      color: "#e8e8e8",
      fontSize: "13px",
    },
    ".cm-textfield:focus": { borderColor: "var(--brand)", outline: "none" },
    ".cm-button": {
      padding: "4px 10px",
      border: "1px solid #454545",
      borderRadius: "4px",
      backgroundColor: "#333333",
      backgroundImage: "none",
      color: "#e8e8e8",
      fontSize: "12px",
    },
    ".cm-button:hover": { backgroundColor: "#454545" },
  },
  { dark: true },
);

const keywordMatcher = new MatchDecorator({
  regexp: /\b(?:defer|errdefer)\b/g,
  decorate: (add, from, to, _, view) => {
    const { name } = syntaxTree(view.state).resolveInner(from, 1);
    if (!/String|Comment|Property/.test(name)) {
      add(from, to, Decoration.mark({ class: "cm-trust-keyword" }));
    }
  },
});

const trustKeywords = ViewPlugin.define(
  (view) => {
    const plugin = {
      decorations: keywordMatcher.createDeco(view),
      update: (update: ViewUpdate) => {
        if (update.docChanged || update.viewportChanged || syntaxTree(update.startState) !== syntaxTree(update.state)) {
          plugin.decorations = keywordMatcher.createDeco(update.view);
        }
      },
    };
    return plugin;
  },
  { decorations: (plugin) => plugin.decorations },
);

const findIndent = ({ state }: EditorView, lineNumber: number) => {
  for (let number = lineNumber; number <= state.doc.lines; number += 1) {
    const { text } = state.doc.line(number);
    const column = text.search(/\S/);
    if (column >= 0) {
      return Math.ceil(column / 2);
    }
  }
  return 0;
};

const createGuides = (view: EditorView): DecorationSet => {
  const guides = [];
  for (const { from, to } of view.visibleRanges) {
    let position = from;
    while (position <= to) {
      const line = view.state.doc.lineAt(position);
      const indent = findIndent(view, line.number);
      if (indent > 0) {
        guides.push(Decoration.line({ attributes: { style: `--indent: ${indent}` } }).range(line.from));
      }
      position = line.to + 1;
    }
  }
  return Decoration.set(guides, true);
};

const indentGuides = ViewPlugin.define(
  (view) => {
    const plugin = {
      decorations: createGuides(view),
      update: (update: ViewUpdate) => {
        if (update.docChanged || update.viewportChanged) {
          plugin.decorations = createGuides(update.view);
        }
      },
    };
    return plugin;
  },
  { decorations: (plugin) => plugin.decorations },
);

const typeNames = [...trustTypes.matchAll(/^(?:type|interface) (\w+)/gm)].map((match) => match[1]);
const functions = [...trustTypes.matchAll(/^declare function (\w+)(\(.*);$/gm)]
  .filter((match) => !typeNames.includes(match[1]))
  .map((match) => ({ label: match[1], detail: match[2], type: "function" }));

const trustCompletion = typescriptLanguage.data.of({
  autocomplete: ifNotIn(
    ["TemplateString", "String", "LineComment", "BlockComment", "PropertyName", "PropertyDefinition", ".", "?."],
    completeFromList([
      ...["defer", "errdefer", "using"].map((label) => ({ label, type: "keyword" })),
      ...typeNames.map((label) => ({ label, type: "type" })),
      ...functions,
    ]),
  ),
});

const createFoldMarker = (isOpen: boolean) => {
  const template = document.querySelector<HTMLTemplateElement>('template[data-icon="chevron"]');
  if (template === null) {
    throw new Error("the page has no chevron icon");
  }
  const marker = document.createElement("span");
  marker.classList.toggle("is-open", isOpen);
  marker.append(template.content.cloneNode(true));
  return marker;
};

export interface Model {
  state: EditorState;
  scroll?: StateEffect<unknown>;
}

export interface Problem {
  line: number;
  column: number;
  message: string;
}

export const createEditor = (
  parent: HTMLElement,
  onRun: () => void,
  onChange: () => void,
  onMove: (line: number, column: number) => void,
) => {
  let current: Model | undefined;

  const reportPosition = ({ doc, selection }: EditorState) => {
    const { head } = selection.main;
    const line = doc.lineAt(head);
    onMove(line.number, head - line.from + 1);
  };

  const extensions = [
    lineNumbers(),
    foldGutter({ markerDOM: createFoldMarker }),
    codeFolding(),
    history(),
    drawSelection(),
    dropCursor(),
    EditorState.allowMultipleSelections.of(true),
    EditorState.tabSize.of(2),
    rectangularSelection(),
    crosshairCursor(),
    indentOnInput(),
    bracketMatching(),
    closeBrackets(),
    autocompletion({ icons: false }),
    highlightActiveLine(),
    highlightActiveLineGutter(),
    highlightSelectionMatches(),
    search({ top: true }),
    javascript({ typescript: true }),
    trustCompletion,
    trustKeywords,
    indentGuides,
    syntaxHighlighting(colors),
    theme,
    EditorView.contentAttributes.of({ "aria-label": "Program", spellcheck: "false" }),
    EditorView.updateListener.of((update) => {
      if (current !== undefined) {
        current.state = update.state;
      }
      if (update.docChanged) {
        onChange();
      }
      if (update.docChanged || update.selectionSet) {
        reportPosition(update.state);
      }
    }),
    keymap.of([
      {
        key: "Mod-Enter",
        run: () => {
          onRun();
          return true;
        },
      },
      ...closeBracketsKeymap,
      ...completionKeymap,
      ...searchKeymap,
      ...foldKeymap,
      ...historyKeymap,
      ...defaultKeymap,
      indentWithTab,
    ]),
  ];

  parent.replaceChildren();
  const view = new EditorView({ parent });

  const createModel = (text: string): Model => ({ state: EditorState.create({ doc: text, extensions }) });

  const show = (model: Model) => {
    if (model === current) {
      return;
    }
    if (current !== undefined) {
      current.scroll = view.scrollSnapshot();
    }
    current = model;
    view.setState(model.state);
    if (model.scroll !== undefined) {
      view.dispatch({ effects: model.scroll });
    }
    reportPosition(model.state);
  };

  const showProblem = ({ line, column, message }: Problem) => {
    const { doc } = view.state;
    const target = doc.line(Math.min(line, doc.lines));
    const from = Math.min(target.from + column - 1, target.to);
    const to = view.state.wordAt(from)?.to ?? Math.min(from + 1, target.to);
    view.dispatch(setDiagnostics(view.state, [{ from, to, severity: "error", message }]));
    view.dispatch({ selection: { anchor: from }, effects: EditorView.scrollIntoView(from, { y: "nearest", yMargin: 60 }) });
  };

  const clearProblems = () => view.dispatch(setDiagnostics(view.state, []));

  return { clearProblems, createModel, focus: () => view.focus(), show, showProblem };
};
