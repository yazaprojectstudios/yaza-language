"use strict";

function codeBeforeComment(line) {
  let inString = false;
  let escaped = false;
  for (let index = 0; index < line.length; index += 1) {
    const character = line[index];
    if (inString) {
      if (escaped) escaped = false;
      else if (character === "\\") escaped = true;
      else if (character === '"') inString = false;
    } else if (character === '"') {
      inString = true;
    } else if (character === "#") {
      return line.slice(0, index);
    }
  }
  return line;
}

function visualIndent(line, tabSize) {
  let width = 0;
  for (const character of line) {
    if (character === " ") width += 1;
    else if (character === "\t") width += tabSize - (width % tabSize);
    else break;
  }
  return width;
}

function blockHeader(line) {
  const code = codeBeforeComment(line).trim();
  if (!code.endsWith(":")) return false;
  return /^(?:start|api|arena_scope|(?:async\s+)?fn|view|shape|variant|impl|controller|service|repository|model|interface|if|elif|else|while|for|match)\b/.test(code) ||
    /^[A-Za-z_][A-Za-z0-9_]*(?:\([^\n]*\))?:$/.test(code);
}

function normalizeSpacingOutsideStrings(text) {
  let out = "";
  let inString = false;
  let escaped = false;
  for (let i = 0; i < text.length; i += 1) {
    const ch = text[i];
    if (inString) {
      out += ch;
      if (escaped) escaped = false;
      else if (ch === "\\") escaped = true;
      else if (ch === '"') inString = false;
      continue;
    }
    if (ch === '"') {
      inString = true;
      out += ch;
      continue;
    }
    if (ch === "#") {
      out += text.slice(i);
      break;
    }
    const two = text.slice(i, i + 2);
    if (two === "==" || two === "!=" || two === "<=" || two === ">=" || two === "->") {
      out = out.replace(/[ \t]+$/, "") + " " + two + " ";
      i += 1;
      while (i + 1 < text.length && (text[i + 1] === " " || text[i + 1] === "\t")) i += 1;
      continue;
    }
    if (ch === "=") {
      out = out.replace(/[ \t]+$/, "") + " = ";
      while (i + 1 < text.length && (text[i + 1] === " " || text[i + 1] === "\t")) i += 1;
      continue;
    }
    if (ch === ",") {
      out = out.replace(/[ \t]+$/, "") + ",";
      if (i + 1 < text.length && text[i + 1] !== " " && text[i + 1] !== "\t" && text[i + 1] !== ")" && text[i + 1] !== "]") {
        out += " ";
      }
      continue;
    }
    out += ch;
  }
  return out;
}

function findMatchingParen(str, openIdx) {
  let depth = 0;
  let inString = false;
  let escaped = false;
  for (let i = openIdx; i < str.length; i += 1) {
    const ch = str[i];
    if (inString) {
      if (escaped) escaped = false;
      else if (ch === "\\") escaped = true;
      else if (ch === '"') inString = false;
    } else if (ch === '"') {
      inString = true;
    } else if (ch === "#") {
      break;
    } else if (ch === "(") {
      depth += 1;
    } else if (ch === ")") {
      depth -= 1;
      if (depth === 0) return i;
    }
  }
  return -1;
}

function splitTopLevelArgs(inner) {
  const args = [];
  let start = 0;
  let depth = 0;
  let inString = false;
  let escaped = false;
  for (let i = 0; i < inner.length; i += 1) {
    const ch = inner[i];
    if (inString) {
      if (escaped) escaped = false;
      else if (ch === "\\") escaped = true;
      else if (ch === '"') inString = false;
    } else if (ch === '"') {
      inString = true;
    } else if (ch === "(" || ch === "[" || ch === "{") {
      depth += 1;
    } else if (ch === ")" || ch === "]" || ch === "}") {
      if (depth > 0) depth -= 1;
    } else if (ch === "," && depth === 0) {
      const part = inner.slice(start, i).trim();
      if (part.length > 0) args.push(part);
      start = i + 1;
    }
  }
  const tail = inner.slice(start).trim();
  if (tail.length > 0) args.push(tail);
  return args;
}

function isNamedArg(arg) {
  return /^[A-Za-z_][A-Za-z0-9_]*\s*=\s*/.test(arg);
}

function wrapLongCallLine(line, indentUnit, baseDepth, maxWidth = 92) {
  const code = codeBeforeComment(line);
  const comment = line.slice(code.length);
  const trimmedCode = code.trim();
  const commentGap = comment.length > 0 && trimmedCode.length > 0 ? " " : "";
  if (trimmedCode.length === 0) return [line];

  // Locate the outermost constructor/call '(' in the line
  let inString = false;
  let escaped = false;
  let openIdx = -1;
  for (let i = 0; i < trimmedCode.length; i += 1) {
    const ch = trimmedCode[i];
    if (inString) {
      if (escaped) escaped = false;
      else if (ch === "\\") escaped = true;
      else if (ch === '"') inString = false;
    } else if (ch === '"') {
      inString = true;
    } else if (ch === "(" && i > 0 && /[A-Za-z0-9_\]]/.test(trimmedCode[i - 1])) {
      const closeIdx = findMatchingParen(trimmedCode, i);
      if (closeIdx > i) {
        const inner = trimmedCode.slice(i + 1, closeIdx);
        const args = splitTopLevelArgs(inner);
        const namedCount = args.filter(isNamedArg).length;
        const fullLen = indentUnit.repeat(baseDepth).length + trimmedCode.length;
        if (namedCount >= 3 || (args.length >= 2 && fullLen > maxWidth)) {
          openIdx = i;
          break;
        }
      }
    }
  }

  if (openIdx < 0) return [indentUnit.repeat(baseDepth) + trimmedCode + commentGap + comment];

  const closeIdx = findMatchingParen(trimmedCode, openIdx);
  const prefix = trimmedCode.slice(0, openIdx + 1);
  const inner = trimmedCode.slice(openIdx + 1, closeIdx);
  const suffix = trimmedCode.slice(closeIdx);
  const args = splitTopLevelArgs(inner);
  const lines = [indentUnit.repeat(baseDepth) + prefix];
  for (let idx = 0; idx < args.length; idx += 1) {
    const comma = idx + 1 < args.length ? "," : "";
    const argLines = wrapLongCallLine(args[idx] + comma, indentUnit, baseDepth + 1, maxWidth);
    for (const argLine of argLines) lines.push(argLine);
  }
  lines.push(indentUnit.repeat(baseDepth) + suffix + commentGap + comment);
  return lines;
}

function formatYaza(source, options = {}) {
  const tabSize = Math.max(2, Math.min(8, Number(options.tabSize) || 4));
  const indent = options.insertSpaces === false ? "\t" : " ".repeat(tabSize);
  const eol = options.eol || (source.includes("\r\n") ? "\r\n" : "\n");
  const maxWidth = Number(options.printWidth) || 92;
  const blocks = [];
  const inputLines = source.replace(/\r\n?/g, "\n").split("\n");
  const outputLines = [];
  let inViewBlock = false;
  let parenDepth = 0;
  let parenBaseDepth = 0;

  for (const rawLine of inputLines) {
    const content = rawLine.trim();
    if (content.length === 0) {
      if (outputLines.length > 0 && outputLines[outputLines.length - 1] !== "") {
        outputLines.push("");
      }
      continue;
    }

    const rawVisual = visualIndent(rawLine, tabSize);
    if (rawVisual === 0 && !content.startsWith("#")) {
      inViewBlock = /^view\s+/.test(content);
    }

    if (inViewBlock && rawVisual > 0) {
      outputLines.push(" ".repeat(rawVisual) + content);
      continue;
    }

    const normalized = normalizeSpacingOutsideStrings(content);
    const codeOnly = codeBeforeComment(normalized).trim();

    if (parenDepth > 0) {
      const startsWithClose = codeOnly.startsWith(")");
      const depthForLine = startsWithClose ? parenBaseDepth : parenBaseDepth + parenDepth;
      outputLines.push(indent.repeat(depthForLine) + normalized);
      // Update parenDepth from codeOnly
      let inStr = false;
      let esc = false;
      for (const ch of codeOnly) {
        if (inStr) {
          if (esc) esc = false;
          else if (ch === "\\") esc = true;
          else if (ch === '"') inStr = false;
        } else if (ch === '"') inStr = true;
        else if (ch === "(") parenDepth += 1;
        else if (ch === ")" && parenDepth > 0) parenDepth -= 1;
      }
      if (parenDepth === 0 && blockHeader(normalized)) {
        blocks.push(normalized);
      }
      continue;
    }

    const sourceDepth = Math.round(rawVisual / tabSize);
    while (blocks.length > sourceDepth) blocks.pop();
    const baseDepth = blocks.length;

    // Track unclosed '(' across lines
    let openDelta = 0;
    let inStr = false;
    let esc = false;
    for (const ch of codeOnly) {
      if (inStr) {
        if (esc) esc = false;
        else if (ch === "\\") esc = true;
        else if (ch === '"') inStr = false;
      } else if (ch === '"') inStr = true;
      else if (ch === "(") openDelta += 1;
      else if (ch === ")" && openDelta > 0) openDelta -= 1;
    }

    if (openDelta > 0) {
      parenBaseDepth = baseDepth;
      parenDepth = openDelta;
      outputLines.push(indent.repeat(baseDepth) + normalized);
      continue;
    }

    const wrapped = wrapLongCallLine(normalized, indent, baseDepth, maxWidth);
    for (const wLine of wrapped) {
      outputLines.push(wLine);
    }
    if (blockHeader(normalized)) blocks.push(normalized);
  }

  while (outputLines.length > 0 && outputLines[outputLines.length - 1] === "") outputLines.pop();
  while (outputLines.length > 0 && outputLines[0] === "") outputLines.shift();
  return outputLines.length === 0 ? "" : outputLines.join(eol) + eol;
}

module.exports = { formatYaza };
