// '.take theirs | mine' - a file changed on disk was merged into the unsaved edits here, and some places both sides
// changed (hitlist #85, docs/usability-round.md §21): 'theirs' gives those places the file's lines - the rest of your
// edits stay, unsaved; 'mine' keeps yours there and writes the file (as '.s!').
function main(args) {
    var doc = Editor.GetActiveDocument();
    var which = (args.length > 0) ? args[0] : "";
    if ((which != "theirs") && (which != "mine")) {
        StatusBar.Show("Usage: .take theirs | mine");
        return;
    }
    if (doc.NumDiskConflicts() == 0) {
        StatusBar.Show("'" + doc.GetName() + "' has no places in conflict with the file");
        return;
    }
    if (which == "mine") {
        if (!doc.Save()) {
            Console.WriteLine("ERR: Unable to save '" + doc.GetName() + "'");
            StatusBar.Show("ERR: Unable to save '" + doc.GetName() + "'");
            return;
        }
        StatusBar.Show("Kept yours - saved '" + doc.GetName() + "'");
        return;
    }
    if (!doc.TakeTheirs()) {
        Console.WriteLine("ERR: Unable to take the file's lines for '" + doc.GetName() + "' - is it still on disk?");
        StatusBar.Show("ERR: Unable to take the file's lines for '" + doc.GetName() + "'");
        return;
    }
    StatusBar.Show("Took the file's lines where '" + doc.GetName() + "' was in conflict");
}
