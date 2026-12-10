#include "writer.h"

#include <windows.h>

int WINAPI wWinMain(
    HINSTANCE hInstance,
    HINSTANCE,
    PWSTR,
    int
)
{
    int argc = 0;

    wchar_t** argv =
        CommandLineToArgvW(
            GetCommandLineW(),
            &argc
        );

    Writer writer(
        hInstance
    );

    if (!writer.start(
            argc,
            argv))
    {
        if (argv)
            LocalFree(argv);

        return 1;
    }

    int result =
        writer.run();

    if (argv)
        LocalFree(argv);

    return result;
}
