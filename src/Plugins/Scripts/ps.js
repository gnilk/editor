// '.ps' - what runs in the background and when it last did something (hitlist #119): per project root the folder
// monitor (events heard, left out by the ignore rules, lost; the flushes to the tree) and git status (runs, in flight
// and for how long), the code index, and the '.run' tool with its live graphs. Something in flight too long says BUSY.
function main(args) {
    var lines = Editor.ProcessStatus();
    for (var i = 0; i < lines.length; i++) {
        Console.WriteLine(lines[i]);
    }
}
