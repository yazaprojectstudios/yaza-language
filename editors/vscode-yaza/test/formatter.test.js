"use strict";

const assert = require("assert");
const { formatYaza } = require("../formatter");

const classifier = [
  "fn classify(value: Number) -> Text:",
  "  if value < -10:",
  "        return \"very negative\"",
  "  if value < 0:",
  "        return \"negative\"",
  "  if value == 0:",
  "        return \"zero\"",
  "  if value <= 10:",
  "        return \"positive\"",
  "  return \"very positive\""
].join("\n");

const expectedClassifier = [
  "fn classify(value: Number) -> Text:",
  "    if value < -10:",
  "        return \"very negative\"",
  "    if value < 0:",
  "        return \"negative\"",
  "    if value == 0:",
  "        return \"zero\"",
  "    if value <= 10:",
  "        return \"positive\"",
  "    return \"very positive\"",
  ""
].join("\n");

assert.strictEqual(formatYaza(classifier), expectedClassifier);
assert.strictEqual(formatYaza(expectedClassifier), expectedClassifier, "formatting must be idempotent");

const variantMatch = [
  "fn describe(value: Result[Text, Text]) -> Text:",
  "    match value:",
  "        ok(text):",
  "            return text",
  "        err(_):",
  "            return \"failed\"",
  "    return \"unreachable\""
].join("\n");
assert.strictEqual(formatYaza(variantMatch), variantMatch + "\n");

const quotedComment = "start:\n    say \"a # inside text\" # trailing note\n";
assert.strictEqual(formatYaza(quotedComment), quotedComment);

const crlf = "start:\r\n  say \"ready\"\r\n";
assert.strictEqual(formatYaza(crlf, { eol: "\r\n" }), "start:\r\n    say \"ready\"\r\n");

const longNamedConstructor = "fn update_item(item: OrderItem) -> OrderItem:\n    let updated: OrderItem = OrderItem(id = item.id, order_id = item.order_id, product_id = item.product_id, name = item.name, theme = item.theme, price = item.price, qty = item.qty, reviewed = 1)\n    return updated\n";
const expectedWrappedConstructor = [
  "fn update_item(item: OrderItem) -> OrderItem:",
  "    let updated: OrderItem = OrderItem(",
  "        id = item.id,",
  "        order_id = item.order_id,",
  "        product_id = item.product_id,",
  "        name = item.name,",
  "        theme = item.theme,",
  "        price = item.price,",
  "        qty = item.qty,",
  "        reviewed = 1",
  "    )",
  "    return updated",
  ""
].join("\n");
assert.strictEqual(formatYaza(longNamedConstructor), expectedWrappedConstructor);
assert.strictEqual(formatYaza(expectedWrappedConstructor), expectedWrappedConstructor);

const operatorAndCommaSpacing = "fn calc(a: Number,b: Number)->Number:\n    let x: Number=a==b # keep x=1,a,b in comment\n    let s: Text=\"x=1,a,b\"\n    return sum_pair(a,b)\n";
const expectedSpacing = [
  "fn calc(a: Number, b: Number) -> Number:",
  "    let x: Number = a == b # keep x=1,a,b in comment",
  "    let s: Text = \"x=1,a,b\"",
  "    return sum_pair(a, b)",
  ""
].join("\n");
assert.strictEqual(formatYaza(operatorAndCommaSpacing), expectedSpacing);

const multilineFnHeader = [
  "fn order_item_insert(",
  "    conn: YazaBaseConnection,",
  "    order_id: Text,",
  "    qty: Number) -> Result[Boolean, Text]:",
  "    let item: OrderItem = OrderItem(",
  "        id = mk_id()",
  "    )",
  "    return ok(true)",
  ""
].join("\n");
assert.strictEqual(formatYaza(multilineFnHeader), multilineFnHeader);

process.stdout.write("YAZA formatter: indentation, match arms, comments, CRLF, wrapping, spacing, and idempotence passed.\n");
