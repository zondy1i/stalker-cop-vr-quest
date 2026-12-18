#include "stdafx.h"

#include "xrEngine/x_ray.h"
#include "xrGame/xrGame.h"
#include "Include/xrRender/xrRender.h"

#if !defined(XR_PLATFORM_WINDOWS)
#include <unistd.h>
#include <stdlib.h>
#include <stdio.h>
#include <getopt.h>
#endif

// Always request high performance GPU
extern "C"
{
// https://docs.nvidia.com/gameworks/content/technologies/desktop/optimus.htm
XR_EXPORT u32 NvOptimusEnablement = 0x00000001; // NVIDIA Optimus

// https://gpuopen.com/amdpowerxpressrequesthighperformance/
XR_EXPORT u32 AmdPowerXpressRequestHighPerformance = 0x00000001; // PowerXpress or Hybrid Graphics
}

std::array<RendererModule*, 2> s_render_modules =
{
#ifdef XR_PLATFORM_WINDOWS
    xray::render::render_r4::GetRendererModule(),
#endif
    xray::render::render_gl::GetRendererModule(),
};

struct tracy_raii
{
    ~tracy_raii()
    {
#ifdef TRACY_ENABLE
        tracy::GetProfiler().RequestShutdown();
        while (!tracy::GetProfiler().HasShutdownFinished())
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
#endif
    }
};

int entry_point(pcstr commandLine)
{
    tracy_raii raii;
    const char* nogame = strstr(commandLine, "-nogame");
    const bool noGameFlag = nogame && (nogame[7] == '\0' || nogame[7] == ' ');
    auto* game = noGameFlag ? nullptr : &xrGame;

    CApplication app{ commandLine, game, s_render_modules };

    return app.Run();
}

#if defined(XR_PLATFORM_WINDOWS)
int StackoverflowFilter(const int exceptionCode)
{
    if (exceptionCode == EXCEPTION_STACK_OVERFLOW)
        return EXCEPTION_EXECUTE_HANDLER;
    return EXCEPTION_CONTINUE_SEARCH;
}

int APIENTRY WinMain(HINSTANCE inst, HINSTANCE prevInst, char* commandLine, int cmdShow)
{
    int result = 0;
    // BugTrap can't handle stack overflow exception, so handle it here
    __try
    {
        result = entry_point(commandLine);
    }
    __except (StackoverflowFilter(GetExceptionCode()))
    {
        _resetstkoflw();
        FATAL("stack overflow");
    }

    return result;
}
#elif defined(XR_PLATFORM_ANDROID)
#include <malloc.h>
#include <android/log.h>
static void copvrLogCrash(const char* kind, const char* msg)
{
    __android_log_print(ANDROID_LOG_FATAL, "CoPVR", "CRASH [%s]: %s", kind, msg ? msg : "(null)");
    if (FILE* f = fopen("/sdcard/stalker_cop/_userdara/last_crash.txt", "wb"))
    {
        fprintf(f, "CRASH [%s]: %s\n", kind, msg ? msg : "(null)");
        fclose(f);
    }
}
extern "C" XR_EXPORT int SDL_main(int argc, char* argv[])
{
#if defined(M_BIONIC_SET_HEAP_TAGGING_LEVEL)
    mallopt(M_BIONIC_SET_HEAP_TAGGING_LEVEL, M_HEAP_TAGGING_LEVEL_NONE);
#endif
    int result = EXIT_FAILURE;

    try
    {
        char* commandLine = nullptr;
        int i;
        if (argc > 1)
        {
            size_t sum = 1;
            for (i = 1; i < argc; ++i)
                sum += strlen(argv[i]) + 1;

            commandLine = (char*)xr_malloc(sum);
            ZeroMemory(commandLine, sum);

            // SDL passes complete paths, but Core.Params splits at spaces.
            // Enter the selected folder before flattening the argument list.
            const char* directory = nullptr;
            for (i = 1; i + 1 < argc; ++i)
            {
                if (strcmp(argv[i], "-dir") != 0) continue;
                directory = argv[i + 1];
                if (chdir(directory) != 0)
                {
                    __android_log_print(ANDROID_LOG_ERROR, "CoPVR", "Cannot enter %s", directory);
                    xr_free(commandLine);
                    return EXIT_FAILURE;
                }
                break;
            }
            for (i = 1; i < argc; ++i)
            {
                const char* argument = argv[i];
                if (directory && strchr(directory, ' '))
                {
                    if (argument == directory) argument = ".";
                    else if (strcmp(argv[i - 1], "-fsltx") == 0 &&
                        strncmp(argument, directory, strlen(directory)) == 0 && argument[strlen(directory)] == '/')
                        argument += strlen(directory) + 1;
                }
                strcat(commandLine, argument);
                strcat(commandLine, " ");
            }

            result = entry_point(commandLine);

            xr_free(commandLine);
        }
        else
            result = entry_point("");
    }
    catch (const std::overflow_error& e)
    {
        copvrLogCrash("overflow_error", e.what());
        _resetstkoflw();
        FATAL_F("stack overflow: %s", e.what());
    }
    catch (const std::runtime_error& e)
    {
        copvrLogCrash("runtime_error", e.what());
        FATAL_F("runtime error: %s", e.what());
    }
    catch (const std::exception& e)
    {
        copvrLogCrash("exception", e.what());
        FATAL_F("exception: %s", e.what());
    }
    catch (...)
    {
    }

    // Benchmark Activity terminates its isolated :game process after this SDL
    // thread has joined. Preserve the final buffered CSV/log rows first.
    if(std::getenv("COPVR_PROFILE_DIR"))fflush(nullptr);
    return result;
}
#else
int main(int argc, char *argv[])
{
    int result = EXIT_FAILURE;

    try
    {
        char* commandLine = nullptr;
        int i;
        if(argc > 1)
        {
            size_t sum = 1;
            for(i = 1; i < argc; ++i)
                sum += strlen(argv[i]) + 1;

            commandLine = (char*)xr_malloc(sum);
            ZeroMemory(commandLine, sum);

            for(i = 1; i < argc; ++i)
            {
                strcat(commandLine, argv[i]);
                strcat(commandLine, " ");
            }

            result = entry_point(commandLine);

            xr_free(commandLine);
        }
        else
            result = entry_point("");
    }
    catch (const std::overflow_error& e)
    {
        copvrLogCrash("overflow_error", e.what());
        _resetstkoflw();
        FATAL_F("stack overflow: %s", e.what());
    }
    catch (const std::runtime_error& e)
    {
        copvrLogCrash("runtime_error", e.what());
        FATAL_F("runtime error: %s", e.what());
    }
    catch (const std::exception& e)
    {
        copvrLogCrash("exception", e.what());
        FATAL_F("exception: %s", e.what());
    }
    catch (...)
    {
    // this executes if f() throws std::string or int or any other unrelated type
    }

    return result;
}
#endif
