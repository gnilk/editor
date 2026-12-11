// expsolver - an expression solver for decimal, hex and binary numbers, answered the way the old 'solve' tool did:
//     solve("0x10 + 5")  -> { ok: true, value: 21 }        format(21) -> "21, 0x15, %0001 0101"
//
// A port of the grammar of github.com/gnilk/solver (C/C++), not its code - same prefixes, same output, C's operators
// and precedence on top. No variables, no functions.
//
// Numbers:   12  1.5  1e3  0x1f  $1f  x1f (hex)  0b101  %101 (binary)  0o17 (octal)  - '_' between digits: 0xffff_0000
//            '%' is binary only where a number is expected ('%101 + 1'); after a value it is the remainder ('7 % 3')
// Operators, lowest first (as C, plus '**'):
//     ?:   ||   &&   |   ^   &   == !=   < <= > >=   << >>   + -   * / %   unary - + ~ !   **
// '^' is xor (as C), '**' the power. Comparisons and logic give 1 or 0; '?' takes any non-zero as true.
//
// Values are JS numbers (doubles): whole numbers are exact up to 2^53 - a value beyond that is shown with a note.
// The bit operators (& | ^ ~ << >>) need whole numbers and work on 64 bits; a negative operand is two's complement.
//
// Used by Scripts/solve.js; loaded with require("expsolver").

var TWO_32 = 4294967296;
var TWO_53 = 9007199254740992;
var TWO_63 = 9223372036854775808;
var TWO_64 = 18446744073709551616;

var OPERATORS = ["**", "<<", ">>", "<=", ">=", "==", "!=", "&&", "||",
                 "+", "-", "*", "/", "%", "&", "|", "^", "~", "!", "<", ">", "(", ")", "?", ":"];

// Binary operators by level, lowest first; the ternary sits above them, unary and '**' below
var LEVELS = [["||"], ["&&"], ["|"], ["^"], ["&"], ["==", "!="], ["<", "<=", ">", ">="], ["<<", ">>"], ["+", "-"],
              ["*", "/", "%"]];

// Solve a text. Returns { ok: true, value, inexact } or { ok: false, error, pos } - pos is the column (from 0) the
// error is at, for a caret under the expression.
function solve(text) {
    try {
        var tokens = tokenize(String(text));
        var parser = new Parser(tokens);
        var tree = parser.parseAll();
        var state = { inexact: false };
        var value = evaluate(tree, state);
        return { ok: true, value: value, inexact: state.inexact };
    } catch (e) {
        if ((e != null) && (e.isSolveError === true)) {
            return { ok: false, error: e.message, pos: e.pos };
        }
        throw e;
    }
}

// The answer line: "21, 0x15, %0001 0101". A negative whole number shows its two's complement in 32 bits (64 when it
// doesn't fit); a fraction shows its whole part (towards zero, as C's cast) after it.
function format(value, inexact) {
    var note = inexact ? "  (beyond 2^53 - may be rounded)" : "";
    if (!isFinite(value)) {
        return String(value);
    }
    if (value == Math.floor(value)) {
        return formatWhole(value) + note;
    }
    var whole = (value < 0) ? Math.ceil(value) : Math.floor(value);
    return formatDecimal(value) + "  (whole part: " + formatWhole(whole) + ")" + note;
}

function formatWhole(value) {
    if ((value >= TWO_64) || (value < -TWO_63)) {
        return formatDecimal(value);
    }
    var hex = toHex(value);
    return formatDecimal(value) + ", 0x" + hex + ", %" + hexToGroupedBinary(hex);
}

function formatDecimal(value) {
    if (value == Math.floor(value) && (Math.abs(value) < 1e21)) {
        return wholeToString(value);
    }
    // 15 significant digits: 0.1 + 0.2 is 0.3, not 0.30000000000000004
    return String(parseFloat(value.toPrecision(15)));
}

// Number.toString gives exponents from 1e21 on, and is not exact for every whole double in every engine - build it
// from the 32-bit words instead
function wholeToString(value) {
    if (Math.abs(value) <= TWO_53) {
        return String(value);
    }
    // Dividing a double by 65536 is exact, so the 16-bit limbs are; then long division by 10 on the limbs (every step
    // stays far below 2^53)
    var sign = (value < 0) ? "-" : "";
    var rest = Math.abs(value);
    var limbs = [];     // most significant first
    while (rest > 0) {
        var high = Math.floor(rest / 65536);
        limbs.unshift(rest - (high * 65536));
        rest = high;
    }
    var digits = "";
    while (limbs.length > 0) {
        var remainder = 0;
        for (var i = 0; i < limbs.length; i++) {
            var current = (remainder * 65536) + limbs[i];
            limbs[i] = Math.floor(current / 10);
            remainder = current - (limbs[i] * 10);
        }
        digits = String(remainder) + digits;
        while ((limbs.length > 0) && (limbs[0] == 0)) {
            limbs.shift();
        }
    }
    return sign + digits;
}

function toHex(value) {
    var words;
    if (value >= 0) {
        words = toWords(value);
        if (words.hi == 0) {
            return words.lo.toString(16);
        }
        return words.hi.toString(16) + pad(words.lo.toString(16), 8);
    }
    words = toWords(value);
    if (value >= -2147483648) {
        return pad(words.lo.toString(16), 8);
    }
    return pad(words.hi.toString(16), 8) + pad(words.lo.toString(16), 8);
}

// One group of four bits per hex digit
function hexToGroupedBinary(hex) {
    var groups = [];
    for (var i = 0; i < hex.length; i++) {
        groups.push(pad(parseInt(hex.charAt(i), 16).toString(2), 4));
    }
    return groups.join(" ");
}

function pad(text, width) {
    while (text.length < width) {
        text = "0" + text;
    }
    return text;
}

//
// Tokens
//

function SolveError(message, pos) {
    this.message = message;
    this.pos = pos;
    this.isSolveError = true;
}

function fail(message, pos) {
    throw new SolveError(message, pos);
}

function isDigit(ch) {
    return (ch >= "0") && (ch <= "9");
}

function isNameChar(ch) {
    return ((ch >= "a") && (ch <= "z")) || ((ch >= "A") && (ch <= "Z")) || isDigit(ch) || (ch == "_");
}

function digitValue(ch) {
    var lower = ch.toLowerCase();
    if (isDigit(lower)) {
        return lower.charCodeAt(0) - 48;
    }
    if ((lower >= "a") && (lower <= "f")) {
        return lower.charCodeAt(0) - 87;
    }
    return 99;
}

function tokenize(text) {
    var tokens = [];
    var pos = 0;
    while (pos < text.length) {
        var ch = text.charAt(pos);
        if ((ch == " ") || (ch == "\t")) {
            pos++;
            continue;
        }
        var prev = (tokens.length > 0) ? tokens[tokens.length - 1] : null;
        var expectValue = (prev == null) || ((prev.kind == "op") && (prev.text != ")"));
        var number = readNumber(text, pos, expectValue);
        if (number != null) {
            tokens.push(number);
            pos = number.end;
            continue;
        }
        if (isNameChar(ch)) {
            var start = pos;
            while ((pos < text.length) && isNameChar(text.charAt(pos))) {
                pos++;
            }
            fail("unknown name '" + text.substring(start, pos) + "' - no variables or functions", start);
        }
        var op = null;
        for (var i = 0; i < OPERATORS.length; i++) {
            if (text.substr(pos, OPERATORS[i].length) == OPERATORS[i]) {
                op = OPERATORS[i];
                break;
            }
        }
        if (op == null) {
            fail("unexpected '" + ch + "'", pos);
        }
        tokens.push({ kind: "op", text: op, pos: pos, end: pos + op.length });
        pos += op.length;
    }
    tokens.push({ kind: "end", text: "", pos: text.length, end: text.length });
    return tokens;
}

// A number at pos, or null when there is none. expectValue: a value may stand here (so '%101' is binary, not '%')
function readNumber(text, pos, expectValue) {
    var ch = text.charAt(pos);
    var next = text.charAt(pos + 1);
    var lowerNext = next.toLowerCase();
    if ((ch == "0") && ((lowerNext == "x") || (lowerNext == "b") || (lowerNext == "o"))) {
        var base = (lowerNext == "x") ? 16 : ((lowerNext == "b") ? 2 : 8);
        return readDigits(text, pos, pos + 2, base);
    }
    if (ch == "$") {
        return readDigits(text, pos, pos + 1, 16);
    }
    if (expectValue && (ch == "%") && ((next == "0") || (next == "1"))) {
        return readDigits(text, pos, pos + 1, 2);
    }
    // 'x1f' - the old tool's hex; only where a value stands and only hex digits follow (no names exist to clash)
    if (expectValue && ((ch == "x") || (ch == "X")) && (digitValue(next) < 16)) {
        var end = pos + 1;
        while ((end < text.length) && ((digitValue(text.charAt(end)) < 16) || (text.charAt(end) == "_"))) {
            end++;
        }
        if ((end >= text.length) || !isNameChar(text.charAt(end))) {
            return readDigits(text, pos, pos + 1, 16);
        }
        return null;
    }
    if (isDigit(ch) || ((ch == ".") && isDigit(next))) {
        return readDecimal(text, pos);
    }
    return null;
}

// Digits of a base from 'from' on; the token starts at 'start' (its prefix)
function readDigits(text, start, from, base) {
    var pos = from;
    var value = 0;
    var count = 0;
    var inexact = false;
    while (pos < text.length) {
        var ch = text.charAt(pos);
        if ((ch == "_") && (count > 0)) {
            pos++;
            continue;
        }
        var digit = digitValue(ch);
        if (digit >= base) {
            break;
        }
        value = (value * base) + digit;
        if (value > TWO_53) {
            inexact = true;
        }
        count++;
        pos++;
    }
    if (count == 0) {
        fail("a number needs digits after '" + text.substring(start, from) + "'", start);
    }
    if ((pos < text.length) && isNameChar(text.charAt(pos))) {
        fail("'" + text.charAt(pos) + "' is not a base " + base + " digit", pos);
    }
    return { kind: "num", value: value, inexact: inexact, pos: start, end: pos };
}

function readDecimal(text, start) {
    var pos = start;
    var digits = "";
    while ((pos < text.length) && (isDigit(text.charAt(pos)) || ((text.charAt(pos) == "_") && (digits.length > 0)))) {
        if (text.charAt(pos) != "_") {
            digits += text.charAt(pos);
        }
        pos++;
    }
    if ((pos < text.length) && (text.charAt(pos) == ".")) {
        digits += ".";
        pos++;
        while ((pos < text.length) && isDigit(text.charAt(pos))) {
            digits += text.charAt(pos);
            pos++;
        }
    }
    var e = text.charAt(pos);
    if (((e == "e") || (e == "E")) && (pos + 1 < text.length)) {
        var expPos = pos + 1;
        var exp = "e";
        if ((text.charAt(expPos) == "+") || (text.charAt(expPos) == "-")) {
            exp += text.charAt(expPos);
            expPos++;
        }
        if (isDigit(text.charAt(expPos))) {
            while ((expPos < text.length) && isDigit(text.charAt(expPos))) {
                exp += text.charAt(expPos);
                expPos++;
            }
            digits += exp;
            pos = expPos;
        }
    }
    if ((pos < text.length) && isNameChar(text.charAt(pos))) {
        fail("'" + text.charAt(pos) + "' is not a decimal digit", pos);
    }
    var value = parseFloat(digits);
    var inexact = (value == Math.floor(value)) && (Math.abs(value) > TWO_53);
    return { kind: "num", value: value, inexact: inexact, pos: start, end: pos };
}

//
// Parser - builds a small tree, so '?:', '&&' and '||' evaluate only the side they take (a '1/0' not taken is fine)
//

function Parser(tokens) {
    this.tokens = tokens;
    this.index = 0;
}

Parser.prototype.peek = function () {
    return this.tokens[this.index];
};

Parser.prototype.next = function () {
    var token = this.tokens[this.index];
    if (token.kind != "end") {
        this.index++;
    }
    return token;
};

Parser.prototype.isOp = function (text) {
    var token = this.peek();
    return (token.kind == "op") && (token.text == text);
};

Parser.prototype.parseAll = function () {
    if (this.peek().kind == "end") {
        fail("nothing to solve", 0);
    }
    var tree = this.parseTernary();
    var token = this.peek();
    if (token.kind != "end") {
        if ((token.kind == "op") && (token.text == ")")) {
            fail("')' without a '('", token.pos);
        }
        fail("expected an operator here", token.pos);
    }
    return tree;
};

Parser.prototype.parseTernary = function () {
    var condition = this.parseLevel(0);
    if (!this.isOp("?")) {
        return condition;
    }
    var question = this.next();
    var whenTrue = this.parseTernary();
    if (!this.isOp(":")) {
        fail("'?' needs a ':' - <test> ? <if true> : <if false>", this.peek().pos);
    }
    this.next();
    var whenFalse = this.parseTernary();
    return { op: "?", a: condition, b: whenTrue, c: whenFalse, pos: question.pos };
};

Parser.prototype.parseLevel = function (level) {
    if (level >= LEVELS.length) {
        return this.parseUnary();
    }
    var left = this.parseLevel(level + 1);
    while (this.peek().kind == "op") {
        var token = this.peek();
        if (LEVELS[level].indexOf(token.text) < 0) {
            break;
        }
        this.next();
        var right = this.parseLevel(level + 1);
        left = { op: token.text, a: left, b: right, pos: token.pos };
    }
    return left;
};

// -2 ** 2 is -4: the power binds tighter than the sign in front of it (as Python), and is right-associative
Parser.prototype.parseUnary = function () {
    var token = this.peek();
    if ((token.kind == "op") && ((token.text == "-") || (token.text == "+") || (token.text == "~") ||
                                 (token.text == "!"))) {
        this.next();
        var operand = this.parseUnary();
        return { op: "unary" + token.text, a: operand, pos: token.pos };
    }
    return this.parsePower();
};

Parser.prototype.parsePower = function () {
    var base = this.parsePrimary();
    if (!this.isOp("**")) {
        return base;
    }
    var token = this.next();
    var exponent = this.parseUnary();
    return { op: "**", a: base, b: exponent, pos: token.pos };
};

Parser.prototype.parsePrimary = function () {
    var token = this.next();
    if (token.kind == "num") {
        return { op: "num", value: token.value, inexact: token.inexact, pos: token.pos };
    }
    if ((token.kind == "op") && (token.text == "(")) {
        if (this.isOp(")")) {
            fail("empty '()'", this.peek().pos);
        }
        var inner = this.parseTernary();
        if (!this.isOp(")")) {
            fail("missing ')' for the '(' at column " + (token.pos + 1), this.peek().pos);
        }
        this.next();
        return inner;
    }
    if (token.kind == "end") {
        fail("the expression ends where a number should be", token.pos);
    }
    fail("expected a number, not '" + token.text + "'", token.pos);
};

//
// Evaluation
//

function evaluate(node, state) {
    switch (node.op) {
        case "num":
            if (node.inexact) {
                state.inexact = true;
            }
            return node.value;
        case "?":
            return (evaluate(node.a, state) != 0) ? evaluate(node.b, state) : evaluate(node.c, state);
        case "&&":
            return ((evaluate(node.a, state) != 0) && (evaluate(node.b, state) != 0)) ? 1 : 0;
        case "||":
            return ((evaluate(node.a, state) != 0) || (evaluate(node.b, state) != 0)) ? 1 : 0;
        case "unary-":
            return checked(-evaluate(node.a, state), node, state);
        case "unary+":
            return evaluate(node.a, state);
        case "unary!":
            return (evaluate(node.a, state) == 0) ? 1 : 0;
        case "unary~":
            return checked(-whole(evaluate(node.a, state), node) - 1, node, state);
    }
    var a = evaluate(node.a, state);
    var b = evaluate(node.b, state);
    switch (node.op) {
        case "+": return checked(a + b, node, state);
        case "-": return checked(a - b, node, state);
        case "*": return checked(a * b, node, state);
        case "**": return checked(Math.pow(a, b), node, state);
        case "/":
            if (b == 0) {
                fail("division by zero", node.pos);
            }
            return checked(a / b, node, state);
        case "%":
            if (b == 0) {
                fail("remainder of a division by zero", node.pos);
            }
            return checked(a % b, node, state);
        case "==": return (a == b) ? 1 : 0;
        case "!=": return (a != b) ? 1 : 0;
        case "<": return (a < b) ? 1 : 0;
        case "<=": return (a <= b) ? 1 : 0;
        case ">": return (a > b) ? 1 : 0;
        case ">=": return (a >= b) ? 1 : 0;
        case "<<": return checked(whole(a, node) * Math.pow(2, shiftCount(b, node)), node, state);
        case ">>": return Math.floor(whole(a, node) / Math.pow(2, shiftCount(b, node)));
        case "&": return bitwise(a, b, node, state, function (x, y) { return x & y; });
        case "|": return bitwise(a, b, node, state, function (x, y) { return x | y; });
        case "^": return bitwise(a, b, node, state, function (x, y) { return x ^ y; });
    }
    fail("unknown operator '" + node.op + "'", node.pos);
}

// A result too large for a double is an error; a whole one past 2^53 is kept, with the note
function checked(value, node, state) {
    if (isNaN(value)) {
        fail("not a number (a fraction to a fractional power?)", node.pos);
    }
    if (!isFinite(value)) {
        fail("too large", node.pos);
    }
    if ((value == Math.floor(value)) && (Math.abs(value) > TWO_53)) {
        state.inexact = true;
    }
    return value;
}

function whole(value, node) {
    if (value != Math.floor(value)) {
        fail("'" + displayOp(node.op) + "' needs whole numbers, not " + formatDecimal(value), node.pos);
    }
    if ((value >= TWO_64) || (value < -TWO_63)) {
        fail("'" + displayOp(node.op) + "' works on 64 bits - " + formatDecimal(value) + " doesn't fit", node.pos);
    }
    return value;
}

function displayOp(op) {
    return (op.indexOf("unary") == 0) ? op.substring(5) : op;
}

function shiftCount(value, node) {
    if ((value != Math.floor(value)) || (value < 0) || (value > 63)) {
        fail("a shift is 0 to 63 bits, not " + formatDecimal(value), node.pos);
    }
    return value;
}

// & | ^ on 64 bits, word by word. Two non-negative operands give a non-negative (unsigned) result; with a negative
// one the result is read as signed, as C's int64 would
function bitwise(a, b, node, state, op) {
    var x = toWords(whole(a, node));
    var y = toWords(whole(b, node));
    var hi = op(x.hi, y.hi) >>> 0;
    var lo = op(x.lo, y.lo) >>> 0;
    var signed = (a < 0) || (b < 0);
    return checked(fromWords(hi, lo, signed), node, state);
}

// Two's complement 64-bit words of a whole number in [-2^63, 2^64)
function toWords(value) {
    var magnitude = Math.abs(value);
    var hi = Math.floor(magnitude / TWO_32);
    var lo = magnitude - (hi * TWO_32);
    if (value >= 0) {
        return { hi: hi >>> 0, lo: lo >>> 0 };
    }
    hi = (~hi) >>> 0;
    lo = ((~lo) >>> 0) + 1;
    if (lo == TWO_32) {
        lo = 0;
        hi = (hi + 1) >>> 0;
    }
    return { hi: hi, lo: lo };
}

function fromWords(hi, lo, signed) {
    if (signed && (hi >= 0x80000000)) {
        var negHi = (~hi) >>> 0;
        var negLo = ((~lo) >>> 0) + 1;
        if (negLo == TWO_32) {
            negLo = 0;
            negHi = (negHi + 1) >>> 0;
        }
        return -((negHi * TWO_32) + negLo);
    }
    return (hi * TWO_32) + lo;
}

exports.solve = solve;
exports.format = format;
