function main(args) {
    var theme = Editor.GetCurrentTheme();
    if (theme == null) {
        Console.WriteLine("Current Theme is null!");
        return;
    }
    if (theme.Reload()) {
        StatusBar.Show("Theme reloaded");
    }
}