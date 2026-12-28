// '.ea [name]' / '.action [name]' (hitlist #111) - run an action by name on the editor, as its key would ('.ea GotoBase'
// at the caret of the file in front); no name: the list of every action, with its keys, to run one from.
function main(args) {
    var name = (args.length > 0) ? String(args[0]) : "";
    var lines = Editor.RunAction(name);
    for (var i = 0; i < lines.length; i++) {
        Console.WriteLine(lines[i]);
    }
}
