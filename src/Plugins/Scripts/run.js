// '.run <recipe> [args]' - run a tool and open what it writes (hitlist #75): 'types [type]' (the classes around a type,
// by default the one at the caret - a picture), 'flow [method]' (how calls reach out from a method, by default the one
// at the caret - #107), 'structure
// [git revision]' (what this change did to the structure - a text report). The output is in .goatedit/runs/; run it
// again and the open file is reloaded.
// '.run list' - the recipes (Runs/ in the system assets, runs/ in your user config). '.run stop' - end the one running.
function main(args) {
    var words = [];
    for (var i = 0; i < args.length; i++) {
        if (String(args[i]) != "") {
            words.push(String(args[i]));
        }
    }
    var lines = Editor.RunTool(words.join(" "));
    for (var i = 0; i < lines.length; i++) {
        Console.WriteLine(lines[i]);
    }
}
