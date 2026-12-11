#include "xrCore/xrCore.h"
#include "xrCore/FormatParsers/XML/xrXMLParser.h"
#include <cstdio>
#include <cstring>

static int CheckFallback()
{
    CXml shader;
    if (!shader.Load(_game_shaders_, "d3d11", "stub_default.xml"))
    {
        std::puts("FAIL CXml::Load d3d11/stub_default.xml");
        return 2;
    }
    XML_NODE* root = shader.GetRoot();
    if (!root || shader.ReadAttribInt(root, "version", 0) != 2)
    {
        std::puts("FAIL fallback root or XML version");
        return 3;
    }
    XML_NODE* pass = shader.NavigateToNode(root, "normal:pass");
    if (!pass || std::strcmp(shader.ReadAttrib(pass, "vs", ""), "stub_default") ||
        std::strcmp(shader.ReadAttrib(pass, "ps", ""), "stub_default"))
    {
        std::puts("FAIL normal shader pass");
        return 4;
    }
    for (const char* source : {"d3d11\\stub_default.vs.hlsl", "d3d11\\stub_default.ps.hlsl"})
    {
        IReader* reader = FS.r_open(_game_shaders_, source);
        if (!reader || !reader->length())
        {
            if (reader) FS.r_close(reader);
            std::printf("FAIL shader source %s\n", source);
            return 5;
        }
        FS.r_close(reader);
    }
    return 0;
}

int main(int argc, char** argv)
{
    const bool expectLocalAssets = argc == 2 && std::strcmp(argv[1], "--expect-local-assets") == 0;
    if (argc != 1 && !expectLocalAssets)
        return 1;

    Core._initialize("SdkShaderProbe", nullptr, true, "fs.ltx");
    int result = CheckFallback();
    if (!result)
        result = CheckFallback();

    if (!result && expectLocalAssets &&
        (!FS.exist(_game_config_, "zep-ci-location.ltx") ||
         !FS.exist("$objects$", "zep-ci-location.object") ||
         !FS.exist("$maps$", "zep-ci-location.level")))
    {
        std::puts("FAIL installed game config, object or map");
        result = 6;
    }
    Core._destroy();
    if (!result)
        std::puts("PASS SDK fallback shader XML and sources, cold and cached");
    return result;
}
