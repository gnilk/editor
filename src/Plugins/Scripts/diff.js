// '.diff [base]' (hitlist #68) - the file in front against a revision, side by side: HEAD (the default), bp (the branch
// point - where this branch left its trunk), or any revision git knows ('HEAD~3', a hash). No base: the one it has.
function main(args) {
    var base = (args.length > 0) ? String(args[0]) : "";
    var lines = Editor.ShowDiff(base);
    for (var i = 0; i < lines.length; i++) {
        Console.WriteLine(lines[i]);
    }
}
