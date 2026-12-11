// '.solve <expression>' / '.= <expression>' - solves an expression with decimal, hex and binary numbers and answers in
// all three, as the old 'solve' tool did:   .= 0x10 + 5   ->   21, 0x15, %0001 0101
// The solver is a module (modules/expsolver.js) - the grammar and the numbers are described there.
var expsolver = require("expsolver");

function main(args) {
    // The command line is split on spaces; the expression is all of it
    var text = args.join(" ");
    if (text.replace(/\s/g, "") == "") {
        usage();
        return;
    }
    var result = expsolver.solve(text);
    if (!result.ok) {
        Console.WriteLine("ERR: " + text);
        Console.WriteLine("     " + new Array(result.pos + 1).join(" ") + "^ " + result.error);
        return;
    }
    Console.WriteLine(expsolver.format(result.value, result.inexact));
}

function usage() {
    var lines = [
        "use: .solve <expression> (or .= <expression>) - answers in decimal, hex and binary",
        "  numbers:   12  1.5  0x1f  $1f  0b101  %101  0o17  0xffff_0000",
        "  operators: + - * / % **  << >> & | ^ ~  < <= > >= == !=  && || !  ?:  ( )   ('^' is xor, '**' power)",
        "  e.g.  .= (1 << 12) - 1      .= 0xdead & %1111_0000      .= -5"
    ];
    for (var i = 0; i < lines.length; i++) {
        Console.WriteLine(lines[i]);
    }
}
