// '.ll [text]' - the languages: name, extensions, and for a language file its version, author and where it was loaded
// from; with a text only the languages whose line holds it ('.ll java', '.ll .yml')
function main(args) {
    var languages = Editor.GetLanguageDescriptions();
    var filter = (args.length > 0) ? args.join(" ") : "";
    var shown = [];
    for (var i = 0; i < languages.length; i++) {
        if ((filter.length == 0) || (languages[i].indexOf(filter) >= 0)) {
            shown.push(languages[i]);
        }
    }
    if (filter.length == 0) {
        Console.WriteLine("Supported languages: ", languages.length);
    } else {
        Console.WriteLine("Supported languages matching '" + filter + "': ", shown.length, " of ", languages.length);
    }
    for (var j = 0; j < shown.length; j++) {
        Console.WriteLine(shown[j]);
    }
}
