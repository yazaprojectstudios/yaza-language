#!/usr/bin/env node
"use strict";

// YAZA Language Server Protocol (JSON-RPC 2.0 over stdio)
// Supports: initialize, didOpen, didChange, didSave, diagnostics, hover,
//           completion, definition, documentSymbol, formatting, shutdown, exit.

import fs from "fs";
import os from "os";
import path from "path";
import { spawn } from "child_process";
import { createRequire } from "module";
import { fileURLToPath, pathToFileURL } from "url";

const __filename = fileURLToPath(import.meta.url);
const __dirname = path.dirname(__filename);
const require = createRequire(import.meta.url);

const COMPILER = process.env.YAZA_COMPILER_BIN || "yaza";
const STDLIB_DIR = process.env.YAZA_STDLIB_DIR || path.resolve(__dirname, "..", "std");
const docs = new Map();
const pendingChecks = new Map();

let formatterFn = null;
try {
  formatterFn = require(path.resolve(__dirname, "..", "editors", "vscode-yaza", "formatter.js")).formatYaza;
} catch (_e) {
  formatterFn = null;
}

const KEYWORDS = [
  ["start", "Program entry block"],
  ["fn", "Declare a typed function"],
  ["view", "Declare a compiled Arena-SSR HTML view"],
  ["shape", "Declare a struct-like product type"],
  ["variant", "Declare a tagged sum type"],
  ["use", "Import a stdlib or local module"],
  ["let", "Immutable binding"],
  ["var", "Mutable binding"],
  ["set", "Assign to a mutable binding"],
  ["if", "Conditional branch"],
  ["elif", "Else-if branch"],
  ["else", "Fallback branch"],
  ["match", "Exhaustive variant match"],
  ["while", "Loop while true"],
  ["for", "Iterate over list or range"],
  ["return", "Return from function"],
  ["defer", "Register scope-exit cleanup"],
  ["arena_scope", "Deterministic scoped memory arena"],
  ["async", "Declare async task function"],
  ["spawn", "Spawn parallel task in isolated arena"],
  ["await", "Await Task[T] result"],
  ["borrow", "Non-owning borrow reference"],
  ["assert", "Runtime invariant check"],
  ["say", "Write value to stdout"],
  ["fail", "Abort with message"],
  ["Number", "64-bit signed integer"],
  ["Float64", "64-bit IEEE-754 float"],
  ["Boolean", "true or false"],
  ["Text", "UTF-8 string"],
  ["Bytes", "Byte buffer"],
  ["List", "Typed dynamic array"],
  ["Option", "Optional value (some/none)"],
  ["Result", "Fallible value (ok/err)"],
  ["Task", "Async task handle"]
];

const KEYWORD_DOCS = new Map(KEYWORDS.map(([k, d]) => [k, d]));

function send(msg) {
  const json = JSON.stringify(msg);
  const header = `Content-Length: ${Buffer.byteLength(json, "utf8")}\r\n\r\n`;
  process.stdout.write(header + json);
}

function uriToPath(uri) {
  if (!uri || !uri.startsWith("file://")) return null;
  try {
    return fileURLToPath(uri);
  } catch (_e) {
    return null;
  }
}

function parseSymbols(text) {
  const lines = text.split(/\r?\n/);
  const syms = [];
  for (let i = 0; i < lines.length; i++) {
    const raw = lines[i];
    const mFn = raw.match(/^\s*(?:async\s+)?fn\s+([A-Za-z_][A-Za-z0-9_]*)\s*\(([^)]*)\)(?:\s*->\s*([^\s:]+))?\s*:/);
    if (mFn) {
      syms.push({
        name: mFn[1],
        kind: 12, // Function
        line: i,
        col: Math.max(0, raw.indexOf(mFn[1])),
        detail: raw.trim().replace(/:$/, "")
      });
      continue;
    }
    const mShape = raw.match(/^\s*shape\s+([A-Za-z_][A-Za-z0-9_]*)\s*:/);
    if (mShape) {
      syms.push({
        name: mShape[1],
        kind: 23, // Struct
        line: i,
        col: Math.max(0, raw.indexOf(mShape[1])),
        detail: `shape ${mShape[1]}`
      });
      continue;
    }
    const mVar = raw.match(/^\s*variant\s+([A-Za-z_][A-Za-z0-9_]*)\s*:/);
    if (mVar) {
      syms.push({
        name: mVar[1],
        kind: 10, // Enum
        line: i,
        col: Math.max(0, raw.indexOf(mVar[1])),
        detail: `variant ${mVar[1]}`
      });
      continue;
    }
    const mView = raw.match(/^\s*view\s+([A-Za-z_][A-Za-z0-9_]*)\s*\(([^)]*)\)\s*:/);
    if (mView) {
      syms.push({
        name: mView[1],
        kind: 12,
        line: i,
        col: Math.max(0, raw.indexOf(mView[1])),
        detail: raw.trim().replace(/:$/, "")
      });
    }
  }
  return syms;
}

function canonicalFormat(text) {
  if (formatterFn) {
    return formatterFn(text, { tabSize: 4, insertSpaces: true, eol: "\n" });
  }
  const normalized = text.replace(/\r\n/g, "\n").replace(/\r/g, "\n");
  const lines = normalized.split("\n");
  const out = [];
  let blankRun = 0;
  for (let line of lines) {
    let lead = "";
    let i = 0;
    while (i < line.length && (line[i] === " " || line[i] === "\t")) {
      lead += line[i] === "\t" ? "    " : " ";
      i++;
    }
    const body = line.slice(i).replace(/[ \t]+$/g, "");
    const finalLine = body.length === 0 ? "" : lead + body;
    if (finalLine === "") {
      blankRun++;
      if (blankRun <= 2) out.push("");
    } else {
      blankRun = 0;
      out.push(finalLine);
    }
  }
  while (out.length > 0 && out[out.length - 1] === "") out.pop();
  return out.length === 0 ? "" : out.join("\n") + "\n";
}

function wordAt(text, pos) {
  const lines = text.split(/\r?\n/);
  const line = lines[pos.line] || "";
  const ch = pos.character;
  let start = ch;
  while (start > 0 && /[A-Za-z0-9_]/.test(line[start - 1])) start--;
  let end = ch;
  while (end < line.length && /[A-Za-z0-9_]/.test(line[end])) end++;
  return line.slice(start, end);
}

function findImportedFiles(text, docPath) {
  const out = [];
  const dir = docPath ? path.dirname(docPath) : process.cwd();
  const re = /^\s*use\s+"([^"]+)"/gm;
  let m;
  while ((m = re.exec(text)) !== null) {
    const mod = m[1];
    const rel = mod.endsWith(".yz") ? mod : mod + ".yz";
    if (mod.startsWith("std/")) {
      const p = path.resolve(STDLIB_DIR, rel.slice(4));
      if (fs.existsSync(p)) out.push(p);
    } else {
      const p = path.resolve(dir, rel);
      if (fs.existsSync(p)) out.push(p);
    }
  }
  return out;
}

function publishDiagnostics(uri, text) {
  const filePath = uriToPath(uri);
  let targetPath = filePath;
  let tmpPath = null;
  if (!targetPath || !fs.existsSync(targetPath)) {
    tmpPath = path.join(os.tmpdir(), `yaza_lsp_${process.pid}_${Date.now()}.yz`);
    fs.writeFileSync(tmpPath, text, "utf8");
    targetPath = tmpPath;
  }
  if (pendingChecks.has(uri)) {
    try { pendingChecks.get(uri).kill(); } catch (_e) {}
  }
  const env = Object.assign({}, process.env, { YAZA_STDLIB_DIR: STDLIB_DIR });
  const child = spawn(COMPILER, ["check", targetPath, "--format", "json"], { env });
  pendingChecks.set(uri, child);
  let out = "";
  let errOut = "";
  child.stdout.on("data", (d) => { if (out.length < 1048576) out += d.toString("utf8"); });
  child.stderr.on("data", (d) => { if (errOut.length < 1048576) errOut += d.toString("utf8"); });
  child.on("close", (code) => {
    if (pendingChecks.get(uri) === child) pendingChecks.delete(uri);
    if (tmpPath) {
      try { fs.unlinkSync(tmpPath); } catch (_e) {}
    }
    const diags = [];
    if (code !== 0) {
      const combined = (out + "\n" + errOut).trim();
      let parsed = null;
      try { parsed = JSON.parse(out.trim()); } catch (_e) {}
      if (parsed && Array.isArray(parsed.diagnostics)) {
        for (const d of parsed.diagnostics) {
          const ln = Math.max(0, (d.line || 1) - 1);
          const col = Math.max(0, (d.column || 1) - 1);
          diags.push({
            range: { start: { line: ln, character: col }, end: { line: ln, character: col + 1 } },
            severity: 1,
            source: "yaza",
            message: String(d.message || combined)
          });
        }
      } else {
        const m = combined.match(/:(\d+):(\d+)/);
        const ln = m ? Math.max(0, Number(m[1]) - 1) : 0;
        const col = m ? Math.max(0, Number(m[2]) - 1) : 0;
        diags.push({
          range: { start: { line: ln, character: col }, end: { line: ln, character: col + 1 } },
          severity: 1,
          source: "yaza",
          message: combined || "check failed"
        });
      }
    }
    send({ jsonrpc: "2.0", method: "textDocument/publishDiagnostics", params: { uri, diagnostics: diags } });
  });
  child.on("error", () => {
    if (tmpPath) {
      try { fs.unlinkSync(tmpPath); } catch (_e) {}
    }
    send({ jsonrpc: "2.0", method: "textDocument/publishDiagnostics", params: { uri, diagnostics: [] } });
  });
}

function handleRequest(msg) {
  const { id, method, params } = msg;
  if (method === "initialize") {
    send({
      jsonrpc: "2.0",
      id,
      result: {
        capabilities: {
          textDocumentSync: 1,
          hoverProvider: true,
          completionProvider: { triggerCharacters: [".", "_"] },
          definitionProvider: true,
          documentSymbolProvider: true,
          documentFormattingProvider: true
        },
        serverInfo: { name: "yaza-lsp", version: "1.6.2-rc" }
      }
    });
    return;
  }
  if (method === "initialized") return;
  if (method === "shutdown") {
    send({ jsonrpc: "2.0", id, result: null });
    return;
  }
  if (method === "exit") {
    process.exit(0);
  }
  if (method === "textDocument/didOpen" && params && params.textDocument) {
    const td = params.textDocument;
    docs.set(td.uri, td.text || "");
    publishDiagnostics(td.uri, td.text || "");
    return;
  }
  if (method === "textDocument/didChange" && params && params.textDocument && Array.isArray(params.contentChanges) && params.contentChanges.length > 0) {
    const uri = params.textDocument.uri;
    const text = params.contentChanges[params.contentChanges.length - 1].text || "";
    docs.set(uri, text);
    publishDiagnostics(uri, text);
    return;
  }
  if (method === "textDocument/didSave" && params && params.textDocument) {
    const uri = params.textDocument.uri;
    const text = docs.get(uri) || (params.text || "");
    publishDiagnostics(uri, text);
    return;
  }
  if (method === "textDocument/documentSymbol" && params && params.textDocument) {
    const text = docs.get(params.textDocument.uri) || "";
    const result = parseSymbols(text).map((s) => ({
      name: s.name,
      kind: s.kind,
      location: {
        uri: params.textDocument.uri,
        range: {
          start: { line: s.line, character: s.col },
          end: { line: s.line, character: s.col + s.name.length }
        }
      }
    }));
    send({ jsonrpc: "2.0", id, result });
    return;
  }
  if (method === "textDocument/hover" && params && params.textDocument) {
    const text = docs.get(params.textDocument.uri) || "";
    const word = wordAt(text, params.position || { line: 0, character: 0 });
    let info = KEYWORD_DOCS.get(word) || null;
    if (!info) {
      const sym = parseSymbols(text).find((s) => s.name === word);
      if (sym) info = "`" + sym.detail + "`";
    }
    if (!info) {
      for (const imp of findImportedFiles(text, uriToPath(params.textDocument.uri))) {
        const sym = parseSymbols(fs.readFileSync(imp, "utf8")).find((s) => s.name === word);
        if (sym) { info = "`" + sym.detail + "` (" + path.basename(imp) + ")"; break; }
      }
    }
    send({ jsonrpc: "2.0", id, result: info ? { contents: { kind: "markdown", value: info } } : null });
    return;
  }
  if (method === "textDocument/completion" && params && params.textDocument) {
    const text = docs.get(params.textDocument.uri) || "";
    const items = KEYWORDS.map(([label, detail]) => ({ label, kind: 14, detail }));
    for (const s of parseSymbols(text)) {
      items.push({ label: s.name, kind: s.kind === 12 ? 3 : 22, detail: s.detail });
    }
    send({ jsonrpc: "2.0", id, result: items });
    return;
  }
  if (method === "textDocument/definition" && params && params.textDocument) {
    const uri = params.textDocument.uri;
    const text = docs.get(uri) || "";
    const word = wordAt(text, params.position || { line: 0, character: 0 });
    const local = parseSymbols(text).find((s) => s.name === word);
    if (local) {
      send({
        jsonrpc: "2.0",
        id,
        result: {
          uri,
          range: {
            start: { line: local.line, character: local.col },
            end: { line: local.line, character: local.col + local.name.length }
          }
        }
      });
      return;
    }
    for (const imp of findImportedFiles(text, uriToPath(uri))) {
      const sym = parseSymbols(fs.readFileSync(imp, "utf8")).find((s) => s.name === word);
      if (sym) {
        send({
          jsonrpc: "2.0",
          id,
          result: {
            uri: pathToFileURL(imp).toString(),
            range: {
              start: { line: sym.line, character: sym.col },
              end: { line: sym.line, character: sym.col + sym.name.length }
            }
          }
        });
        return;
      }
    }
    send({ jsonrpc: "2.0", id, result: null });
    return;
  }
  if (method === "textDocument/formatting" && params && params.textDocument) {
    const text = docs.get(params.textDocument.uri) || "";
    const formatted = canonicalFormat(text);
    const lines = text.split(/\r?\n/);
    const lastLine = Math.max(0, lines.length - 1);
    const lastChar = (lines[lastLine] || "").length;
    send({
      jsonrpc: "2.0",
      id,
      result: formatted === text ? [] : [{
        range: { start: { line: 0, character: 0 }, end: { line: lastLine, character: lastChar } },
        newText: formatted
      }]
    });
    return;
  }
  if (id !== undefined) {
    send({ jsonrpc: "2.0", id, result: null });
  }
}

let buffer = Buffer.alloc(0);
process.stdin.on("data", (chunk) => {
  buffer = Buffer.concat([buffer, chunk]);
  while (true) {
    const hdrEnd = buffer.indexOf("\r\n\r\n");
    if (hdrEnd === -1) break;
    const hdr = buffer.slice(0, hdrEnd).toString("ascii");
    const m = hdr.match(/Content-Length:\s*(\d+)/i);
    if (!m) {
      buffer = buffer.slice(hdrEnd + 4);
      continue;
    }
    const len = Number(m[1]);
    const total = hdrEnd + 4 + len;
    if (buffer.length < total) break;
    const body = buffer.slice(hdrEnd + 4, total).toString("utf8");
    buffer = buffer.slice(total);
    try {
      handleRequest(JSON.parse(body));
    } catch (_e) {}
  }
});
