//
// Created by gnilk on 04.05.23.
//

#ifndef EDITOR_CONSOLEAPIWRAPPER_H
#define EDITOR_CONSOLEAPIWRAPPER_H

#include <string>

#include "duktape.h"

namespace gedit {
    class ConsoleAPIWrapper {
    public:
        duk_ret_t WriteLine(duk_context *ctx);
        static void RegisterModule(duk_context *ctx);
        // The call's arguments as one string, space separated (objects formatted) - Console and StatusBar both
        static std::string JoinArgs(duk_context *ctx);
    private:
        void SendToConsole(const char *str);
    };

    // 'StatusBar.Show(...)': a short confirmation on the status line, for a few seconds ('Buffer saved') - what was asked
    // for ('.theme list') goes to the Console, an error to both (#86)
    class StatusBarAPIWrapper {
    public:
        duk_ret_t Show(duk_context *ctx);
        static void RegisterModule(duk_context *ctx);
    };
}


#endif //EDITOR_CONSOLEAPIWRAPPER_H
