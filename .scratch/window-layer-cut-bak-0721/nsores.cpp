#include "fast/nsores.h"
#include "fast/resource/type/Light.h"

#if defined(NSO_RLGL)
#include <array>
#include <atomic>
#include <cstring>
#include <cmath>
#include <stdexcept>
#include <mutex>
#include <string>
#include <cstdio>
#include <cstdlib>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <list>
#include <algorithm>

#include <stb_image.h>

#include "fast/resource/ResourceType.h"
#include "fast/resource/type/Texture.h"
#include "fast/ucodehandlers.h"
#include "libultraship/libultra/gbi.h"
#include "fast/lus_gbi.h"
#include "ship/Context.h"
#include "ship/resource/File.h"
#include "ship/resource/ResourceManager.h"
#include "ship/resource/archive/ArchiveManager.h"
#include "ship/resource/archive/Archive.h"
#include "ship/resource/archive/O2rArchive.h"
#include "ship/utils/StringHelper.h"
#include "ship/utils/glob.h"
#include "ship/resource/ResourceFactory.h"
#include "ship/resource/factory/BlobFactory.h"
#include "ship/resource/factory/JsonFactory.h"
#include "ship/resource/factory/ShaderFactory.h"
#include "ship/resource/type/Blob.h"
#include "ship/resource/type/Json.h"
#include <variant>
#include "ship/utils/binarytools/MemoryStream.h"
#include "ship/utils/binarytools/BinaryReader.h"
#include <tinyxml2.h>
#include <spdlog/spdlog.h>

extern "C" {
bool DirectoryExists(const char* dirPath);
bool IsPathFile(const char* path);
const char* GetWorkingDirectory(void);
struct NsoFilePathList {   // raylib FilePathList, declared here so this file need not include raylib.h
    unsigned int count;
    char** paths;
};
NsoFilePathList LoadDirectoryFiles(const char* dirPath);
void UnloadDirectoryFiles(NsoFilePathList files);
}

/* NSO: std::filesystem::absolute does not resolve symlinks. If the path already starts with '/', keep it;
 * otherwise prefix GetWorkingDirectory(). GetWorkingDirectory uses a static buffer, so the result is copied. */
static std::string NsoMountAbsolute(const std::string& path) {
    if (!path.empty() && path[0] == '/') {
        return path;
    }
    const char* cwd = GetWorkingDirectory();
    std::string root = (cwd != nullptr && cwd[0] != '\0') ? cwd : "";
    if (root.empty()) {
        return path;
    }
    if (root.back() != '/') {
        root += '/';
    }
    return root + path;
}

static std::string NsoMountExtension(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    const size_t dot = path.find_last_of('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) {
        return {};
    }
    return path.substr(dot);
}

/* NSO: pictures are decoded by the host's raylib (LoadImageFromMemory, exported by NSO like LoadFileData in nsozip.c). Same
 * stb_image underneath, so PNG/BMP give the same pixels as the stbi_load_from_memory call it replaces. struct NsoImage is raylib's
 * Image. The host raylib has no JPEG decoder, so .jpg/.jpeg stay on stbi (see LoadTexture). */
struct NsoImage {
    void* data;
    int width, height, mipmaps, format;
};
extern "C" NsoImage LoadImageFromMemory(const char* fileType, const unsigned char* fileData, int dataSize);
extern "C" void UnloadImage(NsoImage image);
extern "C" void ImageFormat(NsoImage* image, int newFormat);

/* A picture as a new[]'d RGBA8 buffer (w * h * 4), nullptr if it cannot be decoded. fileType is ".png" or ".bmp". */
uint8_t* NsoDecodeRgba(const char* fileType, const void* data, size_t size, int* w, int* h) {
    *w = *h = 0;
    NsoImage img = LoadImageFromMemory(fileType, (const unsigned char*)data, (int)size);
    if (img.data == nullptr) {
        return nullptr;
    }
    ImageFormat(&img, 7);   // PIXELFORMAT_UNCOMPRESSED_R8G8B8A8: gray, gray+alpha and RGB get alpha 255 and equal channels, as stbi's 4 channel request does
    const size_t bytes = (size_t)img.width * img.height * 4;
    uint8_t* out = new uint8_t[bytes];
    memcpy(out, img.data, bytes);
    *w = img.width;
    *h = img.height;
    UnloadImage(img);
    return out;
}

/* NSO: under NSO_RLGL the internal resource helpers take no ArchiveManager (every live caller passed nullptr and the bodies walk
 * NsoRes::MountedArchives). Defining NSO_RLGL_ARCHIVEMANAGER_FORWARD or NSO_RLGL_ARCHIVEMANAGER_NULLGATE keeps the parameter,
 * because those bodies read it. The non-RLGL build keeps the parameter. */
#if defined(NSO_RLGL) && !defined(NSO_RLGL_ARCHIVEMANAGER_FORWARD) && !defined(NSO_RLGL_ARCHIVEMANAGER_NULLGATE)
#define NSO_RLGL_NO_AMGR_ARG 1
#endif

/* NSO: the bytes of a path from the archive objects, last archive first (ArchiveManager::AddArchive let a later archive overwrite
 * mFileToArchive[hash], so a mod over mk64.o2r wins). The archive that has the path answers, even with a null (an empty entry), as
 * ArchiveManager::LoadFile did. Shared by NsoRes::LoadBytes and ResourceManager::LoadFileProcess. */
#if !defined(NSO_RLGL) || defined(NSO_RLGL_ARCHIVEMANAGER)   /* NSO: unused in the default RLGL build; the only callers are under NSO_RLGL_ARCHIVEMANAGER */
static std::shared_ptr<Ship::File> NsoLoadFromArchives(const std::shared_ptr<Ship::ArchiveManager>& manager,
                                                       const std::string& path) {
#if defined(NSO_RLGL_ARCHIVEMANAGER)   /* the previous walk; define this to bring it back */
    if (path.empty() || manager == nullptr) {
        return nullptr;
    }
    const auto& archives = manager->Archives();   // no copy (GetArchives() would allocate a new vector)
    for (auto it = archives.rbegin(); it != archives.rend(); ++it) {
        if (*it != nullptr && (*it)->HasFile(path)) {
            return (*it)->LoadFile(path);
        }
    }
    return nullptr;
#else
    return manager != nullptr ? manager->LoadFile(path) : nullptr;
#endif
}
#endif

#if defined(NSO_RLGL_NO_AMGR_ARG)
const char* NsoHashToCString(uint64_t hash) {
#else
const char* NsoHashToCString(const std::shared_ptr<Ship::ArchiveManager>& manager, uint64_t hash) {
#endif
#if !defined(NSO_RLGL_ARCHIVEMANAGER_FORWARD)   /* the archive-object walk is live; define _FORWARD to bring the ArchiveManager forward back */
    /* NSO: the path of a CRC from the archive objects themselves, last archive first (AddArchive overwrote
     * mHashes[hash] in list order, so a later archive wins). ListFiles() is a shared_ptr to that archive's map, no copy. */
#if defined(NSO_RLGL_ARCHIVEMANAGER_NULLGATE)   /* the previous null-manager early return */
    if (manager == nullptr) {
        return nullptr;
    }
#endif
    const auto& archives = NsoRes::MountedArchives();   // was manager->Archives(): the list NsoRes owns
    for (auto it = archives.rbegin(); it != archives.rend(); ++it) {
        if (*it == nullptr) {
            continue;
        }
        const auto files = (*it)->ListFiles();
        if (files == nullptr) {
            continue;
        }
        auto found = files->find(hash);
        if (found != files->end()) {
            return found->second.c_str();
        }
    }
    return nullptr;
#else
    return manager != nullptr ? manager->HashToCString(hash) : nullptr;
#endif
}

#if defined(NSO_RLGL_NO_AMGR_ARG)
static std::shared_ptr<std::vector<std::string>> NsoListFiles(const std::list<std::string>& includes,
                                                             const std::list<std::string>& excludes) {
#else
static std::shared_ptr<std::vector<std::string>> NsoListFiles(const std::shared_ptr<Ship::ArchiveManager>& manager,
                                                             const std::list<std::string>& includes,
                                                             const std::list<std::string>& excludes) {
#endif
#if !defined(NSO_RLGL_ARCHIVEMANAGER_FORWARD)   /* the archive-object walk is live; define _FORWARD to bring the ArchiveManager forward back */
    /* NSO: the path list from the archive objects themselves, last archive first (AddArchive overwrote mHashes[hash]
     * in list order, so a later archive wins). One path per hash. Same glob_match includes/excludes as ArchiveManager::ListFiles;
     * an empty include list means every file. */
    auto list = std::make_shared<std::vector<std::string>>();
#if defined(NSO_RLGL_ARCHIVEMANAGER_NULLGATE)   /* the previous null-manager early return */
    if (manager == nullptr) {
        return list;
    }
#endif
    auto matches = [](const std::list<std::string>& masks, const std::string& path) {
        for (const auto& m : masks) {
            if (glob_match(m.c_str(), path.c_str())) {
                return true;
            }
        }
        return false;
    };
    std::unordered_set<uint64_t> seen;
    const auto& archives = NsoRes::MountedArchives();   // was manager->Archives(): the list NsoRes owns
    for (auto it = archives.rbegin(); it != archives.rend(); ++it) {
        if (*it == nullptr) {
            continue;
        }
        const auto files = (*it)->ListFiles();
        if (files == nullptr) {
            continue;
        }
        for (const auto& [hash, path] : *files) {
            if (!seen.insert(hash).second) {
                continue;
            }
            if ((includes.empty() || matches(includes, path)) && !matches(excludes, path)) {
                list->push_back(path);
            }
        }
    }
    return list;
#else
    return manager != nullptr ? manager->ListFiles(includes, excludes) : std::make_shared<std::vector<std::string>>();
#endif
}

#if defined(NSO_RLGL_NO_AMGR_ARG)
static std::shared_ptr<std::vector<std::string>> NsoListFiles(const std::string& searchMask) {
#else
static std::shared_ptr<std::vector<std::string>> NsoListFiles(const std::shared_ptr<Ship::ArchiveManager>& manager,
                                                             const std::string& searchMask) {
#endif
    std::list<std::string> includes = {};
    if (!searchMask.empty()) {
        includes.push_back(searchMask);
    }
#if defined(NSO_RLGL_NO_AMGR_ARG)
    return NsoListFiles(includes, {});
#else
    return NsoListFiles(manager, includes, {});
#endif
}

#if defined(NSO_RLGL_NO_AMGR_ARG)
static std::shared_ptr<std::vector<std::string>> NsoListDirectories(const std::string& searchMask) {
#else
static std::shared_ptr<std::vector<std::string>> NsoListDirectories(const std::shared_ptr<Ship::ArchiveManager>& manager,
                                                                   const std::string& searchMask) {
#endif
#if !defined(NSO_RLGL_ARCHIVEMANAGER_FORWARD)   /* the archive-object walk is live; define _FORWARD to bring the ArchiveManager forward back */
    /* NSO: union of the immediate parent directory of every file in every archive (AddArchive inserted
     * filename.substr(0, last '/'), and mDirectories is a union: an earlier archive's directory stays even when a
     * later archive overwrites the same file hash). glob_match filters, and * matches '/'. */
    auto list = std::make_shared<std::vector<std::string>>();
#if defined(NSO_RLGL_ARCHIVEMANAGER_NULLGATE)   /* the previous null-manager early return */
    if (manager == nullptr) {
        return list;
    }
#endif
    std::unordered_set<std::string> dirs;
    const auto& archives = NsoRes::MountedArchives();   // was manager->Archives(): the list NsoRes owns
    for (const auto& archive : archives) {
        if (archive == nullptr) {
            continue;
        }
        const auto files = archive->ListFiles();
        if (files == nullptr) {
            continue;
        }
        for (const auto& [hash, filename] : *files) {
            (void)hash;
            const size_t lastSlash = filename.find_last_of('/');
            if (lastSlash != std::string::npos) {
                dirs.insert(filename.substr(0, lastSlash));
            }
        }
    }
    for (const std::string& dir : dirs) {
        if (glob_match(searchMask.c_str(), dir.c_str())) {
            list->push_back(dir);
        }
    }
    return list;
#else
    return manager != nullptr ? manager->ListDirectories(searchMask) : std::make_shared<std::vector<std::string>>();
#endif
}

#if defined(NSO_RLGL_NO_AMGR_ARG)
static bool NsoHasFile(const std::string& path) {
#else
static bool NsoHasFile(const std::shared_ptr<Ship::ArchiveManager>& manager, const std::string& path) {
#endif
#if !defined(NSO_RLGL_ARCHIVEMANAGER_FORWARD)   /* the archive-object walk is live; define _FORWARD to bring the ArchiveManager forward back */
#if defined(NSO_RLGL_ARCHIVEMANAGER_NULLGATE)   /* the previous null-manager early return */
    if (manager == nullptr) {
        return false;
    }
#endif
    const auto& archives = NsoRes::MountedArchives();   // was manager->Archives(): the list NsoRes owns
    for (const auto& archive : archives) {
        if (archive != nullptr && archive->HasFile(path)) {   // HasFile is CRC64(path) in that archive's map
            return true;
        }
    }
    return false;
#else
    return manager != nullptr && manager->HasFile(path);
#endif
}

#if defined(NSO_RLGL_NO_AMGR_ARG)
static std::shared_ptr<Ship::Archive> NsoArchiveFromFile(const std::string& path) {
#else
static std::shared_ptr<Ship::Archive> NsoArchiveFromFile(const std::shared_ptr<Ship::ArchiveManager>& manager,
                                                         const std::string& path) {
#endif
#if !defined(NSO_RLGL_ARCHIVEMANAGER_FORWARD)   /* the archive-object walk is live; define _FORWARD to bring the ArchiveManager forward back */
#if defined(NSO_RLGL_ARCHIVEMANAGER_NULLGATE)   /* the previous null-manager early return */
    if (manager == nullptr) {
        return nullptr;
    }
#endif
    const auto& archives = NsoRes::MountedArchives();   // was manager->Archives(): the list NsoRes owns
    for (auto it = archives.rbegin(); it != archives.rend(); ++it) {   // later archive wins, as AddArchive overwrote mFileToArchive
        if (*it != nullptr && (*it)->HasFile(path)) {
            return *it;
        }
    }
    return nullptr;
#else
    return manager != nullptr ? manager->GetArchiveFromFile(path) : nullptr;
#endif
}



namespace Fast {
int8_t GetEndOpcodeByUCode(UcodeHandlers ucode) {   // was in DisplayListFactory.cpp
    switch (ucode) {
        case ucode_f3d:
        case ucode_f3db:
        case ucode_f3dex:
        case ucode_f3dexb:
            return F3DEX_G_ENDDL;
        case ucode_f3dex2:
        case ucode_s2dex:
            return F3DEX2_G_ENDDL;
        default:
            return -1;
    }
}
}

namespace NsoRes {
namespace {
struct Binary {   // one parsed Vertex / DisplayList / Matrix; the vectors never change after loading
    std::vector<Vtx> vtx;
    std::vector<Gfx> gfx;
    std::array<uint32_t, 16> mtx{};
    std::vector<char> raw;   // Light: the LightEntry bytes
    std::list<std::string> strs;   // XML DisplayList: the paths its commands point at
    void* ptr = nullptr;   // what RawPointer returns
};
std::mutex gMutex;
std::unordered_map<std::string, std::unique_ptr<Binary>> gBinary;
std::unordered_map<std::string, std::shared_ptr<Ship::IResource>> gTexture;
std::unordered_set<std::string> gNot;   // paths that are not ours (checked once, then straight to the ResourceManager)
std::atomic<bool> gAlt{ false };

#if !defined(NSO_RLGL) || defined(NSO_RLGL_ARCHIVEMANAGER) || defined(NSO_RLGL_ARCHIVEMANAGER_LOADFILE)   /* NSO: unused in the default RLGL build; only the restore macros and the non-RLGL path call it */
std::shared_ptr<Ship::ResourceManager> Manager() {
    return Ship::Context::GetRawInstance()->GetResourceManager();
}
#endif

std::string Clean(const char* path) {
    std::string p = path ? path : "";
    return p.rfind("__OTR__", 0) == 0 ? p.substr(7) : p;
}

uint32_t U32(const std::vector<char>& b, size_t at) {
    uint32_t v = 0;
    std::memcpy(&v, b.data() + at, 4);   // the archives are little endian, as the host
    return v;
}

/* the 64 byte OTR header: byte 0 byte order (0 = little, as the host), type at 4, version at 8 */
bool Header(const Ship::File& f, uint32_t* type, uint32_t* version) {
    if (!f.Buffer || f.Buffer->size() < OTR_HEADER_SIZE || (*f.Buffer)[0] != 0) {
        return false;   // XML, a PNG, big endian or too short: not ours
    }
    *type = U32(*f.Buffer, 4);
    *version = U32(*f.Buffer, 8);
    return true;
}

// XML DisplayList / Vertex (custom tracks, the HM intro). The old XML factories stay under #else.
#define NSO_NAME(x) { #x, (uint64_t)(x) }
#if defined(NSO_RLGL_STDMAP)   /* the original table; define this to bring it back */
const std::unordered_map<std::string, uint64_t> kNames = {   // G_* macro names the XML uses, by name
#else
/* NSO: a plain constant table (looked up one by one, XML display lists are rare). The unordered_map built ~150 strings at
 * startup and its initializer was ~11 KB of code. */
const std::pair<const char*, uint64_t> kNames[] = {   // G_* macro names the XML uses, by name
#endif
    NSO_NAME(G_MTX_PUSH), NSO_NAME(G_MTX_NOPUSH), NSO_NAME(G_MTX_LOAD), NSO_NAME(G_MTX_MUL),
    NSO_NAME(G_MTX_MODELVIEW), NSO_NAME(G_MTX_PROJECTION), NSO_NAME(G_SETOTHERMODE_H), NSO_NAME(G_SETOTHERMODE_L),
    NSO_NAME(G_IM_FMT_RGBA), NSO_NAME(G_IM_FMT_YUV), NSO_NAME(G_IM_FMT_CI), NSO_NAME(G_IM_FMT_IA), NSO_NAME(G_IM_FMT_I),
    NSO_NAME(G_IM_SIZ_4b), NSO_NAME(G_IM_SIZ_8b), NSO_NAME(G_IM_SIZ_16b), NSO_NAME(G_IM_SIZ_32b), NSO_NAME(G_IM_SIZ_DD),
    NSO_NAME(G_IM_SIZ_8b_LOAD_BLOCK), { "G_IM_SIZ_16b_LOAD_BLOCK", G_IM_SIZ_16b }, NSO_NAME(G_TX_MIRROR),
    NSO_NAME(G_TX_CLAMP), NSO_NAME(G_TT_NONE), NSO_NAME(G_TT_RGBA16), NSO_NAME(G_TT_IA16),
    NSO_NAME(G_SHADE), NSO_NAME(G_LIGHTING), NSO_NAME(G_SHADING_SMOOTH), NSO_NAME(G_ZBUFFER), NSO_NAME(G_TEXTURE_GEN),
    NSO_NAME(G_TEXTURE_GEN_LINEAR), NSO_NAME(G_CULL_BACK), NSO_NAME(G_CULL_FRONT), NSO_NAME(G_CULL_BOTH),
    NSO_NAME(G_FOG), NSO_NAME(G_CLIPPING), NSO_NAME(G_AD_PATTERN), NSO_NAME(G_AD_NOTPATTERN), NSO_NAME(G_AD_DISABLE),
    NSO_NAME(G_AD_NOISE), NSO_NAME(G_CD_MAGICSQ), NSO_NAME(G_CD_BAYER), NSO_NAME(G_CD_NOISE), NSO_NAME(G_CK_NONE),
    NSO_NAME(G_CK_KEY), NSO_NAME(G_TC_CONV), NSO_NAME(G_TC_FILTCONV), NSO_NAME(G_TC_FILT), NSO_NAME(G_TF_POINT),
    NSO_NAME(G_TF_AVERAGE), NSO_NAME(G_TF_BILERP), NSO_NAME(G_TL_TILE), NSO_NAME(G_TL_LOD), NSO_NAME(G_TD_CLAMP),
    NSO_NAME(G_TD_SHARPEN), NSO_NAME(G_TD_DETAIL), NSO_NAME(G_TP_NONE), NSO_NAME(G_TP_PERSP), NSO_NAME(G_CYC_1CYCLE),
    NSO_NAME(G_CYC_COPY), NSO_NAME(G_CYC_FILL), NSO_NAME(G_CYC_2CYCLE), NSO_NAME(G_PM_1PRIMITIVE),
    NSO_NAME(G_PM_NPRIMITIVE), NSO_NAME(G_ZS_PIXEL), NSO_NAME(G_ZS_PRIM), NSO_NAME(G_RM_FOG_SHADE_A),
    NSO_NAME(G_RM_FOG_PRIM_A), NSO_NAME(G_RM_PASS), NSO_NAME(G_RM_ADD), NSO_NAME(G_RM_ADD2), NSO_NAME(G_RM_NOOP),
    NSO_NAME(G_RM_OPA_SURF), NSO_NAME(G_RM_ZB_OPA_SURF), NSO_NAME(G_RM_ZB_OPA_SURF2), NSO_NAME(G_RM_ZB_OPA_DECAL),
    NSO_NAME(G_RM_ZB_OPA_DECAL2), NSO_NAME(G_RM_ZB_XLU_SURF), NSO_NAME(G_RM_ZB_XLU_SURF2), NSO_NAME(G_RM_ZB_XLU_DECAL),
    NSO_NAME(G_RM_ZB_XLU_DECAL2), NSO_NAME(G_RM_ZB_CLD_SURF), NSO_NAME(G_RM_ZB_CLD_SURF2),
    NSO_NAME(G_RM_AA_ZB_OPA_SURF), NSO_NAME(G_RM_AA_ZB_OPA_SURF2), NSO_NAME(G_RM_AA_ZB_XLU_SURF),
    NSO_NAME(G_RM_AA_ZB_XLU_SURF2), NSO_NAME(G_RM_AA_ZB_OPA_DECAL), NSO_NAME(G_RM_AA_ZB_OPA_DECAL2),
    NSO_NAME(G_RM_AA_ZB_XLU_DECAL), NSO_NAME(G_RM_AA_ZB_XLU_DECAL2), NSO_NAME(G_RM_AA_ZB_OPA_INTER),
    NSO_NAME(G_RM_AA_ZB_OPA_INTER2), NSO_NAME(G_RM_AA_ZB_XLU_INTER), NSO_NAME(G_RM_AA_ZB_XLU_INTER2),
    NSO_NAME(G_RM_AA_ZB_XLU_LINE), NSO_NAME(G_RM_AA_ZB_XLU_LINE2), NSO_NAME(G_RM_AA_ZB_DEC_LINE),
    NSO_NAME(G_RM_AA_ZB_DEC_LINE2), NSO_NAME(G_RM_AA_ZB_TEX_EDGE), NSO_NAME(G_RM_AA_ZB_TEX_EDGE2),
    NSO_NAME(G_RM_AA_ZB_TEX_INTER), NSO_NAME(G_RM_AA_ZB_TEX_INTER2), NSO_NAME(G_RM_AA_ZB_SUB_SURF),
    NSO_NAME(G_RM_AA_ZB_SUB_SURF2), NSO_NAME(G_RM_AA_ZB_PCL_SURF), NSO_NAME(G_RM_AA_ZB_PCL_SURF2),
    NSO_NAME(G_RM_AA_ZB_OPA_TERR), NSO_NAME(G_RM_AA_ZB_OPA_TERR2), NSO_NAME(G_RM_AA_ZB_TEX_TERR),
    NSO_NAME(G_RM_AA_ZB_TEX_TERR2), NSO_NAME(G_RM_AA_ZB_SUB_TERR), NSO_NAME(G_RM_AA_ZB_SUB_TERR2),
};
const std::pair<const char*, uint64_t> kCombine[] = {   // matched by prefix, in this order (as the factory did)
    NSO_NAME(G_CCMUX_COMBINED), NSO_NAME(G_CCMUX_TEXEL0), NSO_NAME(G_CCMUX_TEXEL1), NSO_NAME(G_CCMUX_PRIMITIVE),
    NSO_NAME(G_CCMUX_SHADE), NSO_NAME(G_CCMUX_ENVIRONMENT), NSO_NAME(G_CCMUX_1), NSO_NAME(G_CCMUX_NOISE),
    NSO_NAME(G_CCMUX_0), NSO_NAME(G_CCMUX_CENTER), NSO_NAME(G_CCMUX_K4), NSO_NAME(G_CCMUX_SCALE),
    NSO_NAME(G_CCMUX_COMBINED_ALPHA), NSO_NAME(G_CCMUX_TEXEL0_ALPHA), NSO_NAME(G_CCMUX_TEXEL1_ALPHA),
    NSO_NAME(G_CCMUX_PRIMITIVE_ALPHA), NSO_NAME(G_CCMUX_SHADE_ALPHA), NSO_NAME(G_CCMUX_ENV_ALPHA),
    NSO_NAME(G_CCMUX_LOD_FRACTION), NSO_NAME(G_CCMUX_PRIM_LOD_FRAC), NSO_NAME(G_CCMUX_K5), NSO_NAME(G_ACMUX_COMBINED),
    NSO_NAME(G_ACMUX_TEXEL0), NSO_NAME(G_ACMUX_TEXEL1), NSO_NAME(G_ACMUX_PRIMITIVE), NSO_NAME(G_ACMUX_SHADE),
    NSO_NAME(G_ACMUX_ENVIRONMENT), NSO_NAME(G_ACMUX_1), NSO_NAME(G_ACMUX_0), NSO_NAME(G_ACMUX_LOD_FRACTION),
    NSO_NAME(G_ACMUX_PRIM_LOD_FRAC),
};
#if defined(NSO_RLGL_STDMAP)
uint64_t Name(const char* s, uint64_t def = 0) {
    auto it = s ? kNames.find(s) : kNames.end();
    return it != kNames.end() ? it->second : def;
}
#else
uint64_t Name(const char* s, uint64_t def = 0) {
    if (s) {
        for (const auto& [name, value] : kNames) {   // first match, as the map's initializer kept the first of a duplicate
            if (strcmp(s, name) == 0) return value;
        }
    }
    return def;
}
#endif
uint32_t Combine(const char* s) {
    for (const auto& [name, value] : kCombine) {
        if (s && strncmp(s, name, strlen(name)) == 0) return (uint32_t)value;
    }
    return G_CCMUX_1;
}
uint64_t Flags(const tinyxml2::XMLElement* e) {   // <SetGeometryMode G_ZBUFFER="1" .../>: OR of the attribute names
    uint64_t f = 0;
    for (auto a = e->FirstAttribute(); a; a = a->Next()) f |= Name(a->Name());
    return f;
}
bool Segmented(const std::string& p) {   // ">0x0700..." is a segment address, anything else a resource path
    return p.size() > 2 && p[0] == '>' && p[1] == '0' && (p[2] == 'x' || p[2] == 'X');
}

bool ParseXml(const std::vector<char>& b, Binary* out) {
    tinyxml2::XMLDocument doc;
    if (doc.Parse(b.data(), b.size()) != tinyxml2::XML_SUCCESS || doc.FirstChildElement() == nullptr) return false;
    const std::string root = doc.FirstChildElement()->Name();
    if (root == "Vertex") {
        for (auto c = doc.FirstChildElement()->FirstChildElement("Vtx"); c; c = c->NextSiblingElement("Vtx")) {
            Vtx v{};
            v.v.ob[0] = c->IntAttribute("X"), v.v.ob[1] = c->IntAttribute("Y"), v.v.ob[2] = c->IntAttribute("Z");
            v.v.tc[0] = c->IntAttribute("S"), v.v.tc[1] = c->IntAttribute("T");
            v.v.cn[0] = c->IntAttribute("R"), v.v.cn[1] = c->IntAttribute("G"), v.v.cn[2] = c->IntAttribute("B");
            v.v.cn[3] = c->IntAttribute("A");
            out->vtx.push_back(v);
        }
        out->ptr = out->vtx.empty() ? (void*)out->mtx.data() : (void*)out->vtx.data();
        return true;
    }
    if (root != "DisplayList") return false;
    std::vector<Gfx>& dl = out->gfx;
    auto str = [&](const char* s) { return (uintptr_t)out->strs.emplace_back(s ? s : "").c_str(); };
    for (auto c = doc.FirstChildElement()->FirstChildElement(); c; c = c->NextSiblingElement()) {
        const std::string n = c->Name();
        auto I = [&](const char* a) { return c->IntAttribute(a); };
        auto N = [&](const char* a, uint64_t def = 0) { return (uint32_t)Name(c->Attribute(a), def); };
        auto path = [&](const char* a) { const char* p = c->Attribute(a); return std::string(p ? p : ""); };
        auto tri = [&](int v0, int v1, int v2, int flag) {
            Gfx t = gsSP1TriangleOTR(v0, v1, v2, flag);
            t.words.w0 = (t.words.w0 & 0xFF000000) | v0;
            t.words.w1 |= (v1 << 16) | v2;
            return t;
        };
        auto otrPath = [&](Gfx t, uint32_t op, const std::string& p) {   // the command with a path instead of an address
            t.words.w0 = (t.words.w0 & 0x00FFFFFF) + (op << 24);
            t.words.w1 = str(p.c_str());
            return t;
        };
        Gfx g = gsDPPipeSync();
        if (n == "PipeSync") {
        } else if (n == "Texture") {
            g = gsSPTexture(I("S"), I("T"), I("Level"), I("Tile"), I("On"));
        } else if (n == "SetPrimColor") {
            g = gsDPSetPrimColor(I("M"), I("L"), I("R"), I("G"), I("B"), I("A"));
        } else if (n == "SetPrimDepth") {
            g = gsDPSetPrimDepth(I("Z"), I("DZ"));
        } else if (n == "SetFillColor") {
            g = gsDPSetFillColor(I("C"));
        } else if (n == "SetFogColor") {
            g = gsDPSetFogColor(I("R"), I("G"), I("B"), I("A"));
        } else if (n == "SetBlendColor") {
            g = gsDPSetBlendColor(I("R"), I("G"), I("B"), I("A"));
        } else if (n == "SetEnvColor") {
            g = gsDPSetEnvColor(I("R"), I("G"), I("B"), I("A"));
        } else if (n == "Grayscale") {
            g = gsSPGrayscale(c->BoolAttribute("Enabled"));
        } else if (n == "SetGrayscaleColor") {
            g = gsDPSetGrayscaleColor(I("R"), I("G"), I("B"), I("A"));
        } else if (n == "SetDepthSource") {
            g = gsDPSetDepthSource(I("Mode"));
        } else if (n == "SetAlphaCompare") {
            g = gsDPSetAlphaCompare(I("Mode"));
        } else if (n == "SetAlphaDither") {
            g = gsDPSetAlphaDither(I("Type"));
        } else if (n == "SetColorDither") {
            g = gsDPSetColorDither(I("Type"));
        } else if (n == "SetCombineKey") {
            g = gsDPSetCombineKey(I("Type"));
        } else if (n == "SetTextureFilter") {
            g = gsDPSetTextureFilter(I("Mode"));
        } else if (n == "SetTextureLOD") {
            g = gsDPSetTextureLOD(I("Mode"));
        } else if (n == "SetTextureDetail") {
            g = gsDPSetTextureDetail(I("Type"));
        } else if (n == "SetTexturePersp") {
            g = gsDPSetTexturePersp(I("Enable"));
        } else if (n == "PerspNormalize") {
            g = gsSPPerspNormalize(I("S"));
        } else if (n == "FogPosition") {
            g = gsSPFogPosition(I("Min"), I("Max"));
        } else if (n == "FogFactor") {
            g = gsSPFogFactor(I("FM"), I("FO"));
        } else if (n == "NumLites") {
            g = gsSPNumLights(I("Lites"));
        } else if (n == "Segment") {
            g = gsSPSegment(I("Seg"), I("Base"));
        } else if (n == "Matrix") {
            const std::string p = path("Path");
            if (Segmented(p)) {
                g = gsSPMatrix(strtol(p.c_str() + 1, NULL, 16) | 1, N("Param"));
            } else {
                g = otrPath({ gsSPMatrix(0, N("Param")) }, G_MTX_OTR_FILEPATH, p);
            }
        } else if (n == "PopMatrix") {
            g = gsSPPopMatrix(N("Param"));
        } else if (n == "SetCycleType") {
            g = gsDPSetCycleType(Flags(c));
        } else if (n == "PipelineMode") {
            g = gsDPPipelineMode(Flags(c));
        } else if (n == "TileSync") {
            g = gsDPTileSync();
        } else if (n == "LoadTile") {
            g = gsDPLoadTile(I("T"), I("Uls"), I("Ult"), I("Lrs"), I("Lrt"));
        } else if (n == "SetTextureLUT") {
            g = gsDPSetTextureLUT(N("Mode"));
        } else if (n == "LoadTLUTCmd") {
            g = gsDPLoadTLUTCmd(I("Tile"), I("Count"));
        } else if (n == "SetCombineLERP") {
            auto C = [&](const char* a) { return Combine(c->Attribute(a)); };
            g = gsDPSetCombineLERP_NoMacros(C("A0"), C("B0"), C("C0"), C("D0"), C("Aa0"), C("Ab0"), C("Ac0"), C("Ad0"),
                                            C("A1"), C("B1"), C("C1"), C("D1"), C("Aa1"), C("Ab1"), C("Ac1"), C("Ad1"));
        } else if (n == "LoadSync") {
            g = gsDPLoadSync();
        } else if (n == "LoadBlock") {
            g = gsDPLoadBlock(I("Tile"), I("Uls"), I("Ult"), I("Lrs"), I("Dxt"));
        } else if (n == "LoadBlockWide") {
            Gfx t[2] = { gsDPLoadBlockWide(I("Tile"), I("Uls"), I("Ult"), I("Lrs"), I("Dxt")) };
            dl.push_back(t[0]);
            g = t[1];
        } else if (n == "Triangle1") {
            g = tri(I("V00"), I("V01"), I("V02"), I("Flag0"));
        } else if (n == "Triangles2") {
#ifdef F3DEX_GBI_2
            g = gsSP2Triangles(I("V00"), I("V01"), I("V02"), I("Flag0"), I("V10"), I("V11"), I("V12"), I("Flag1"));
#else
            dl.push_back(tri(I("V00"), I("V01"), I("V02"), I("Flag0")));
            g = tri(I("V10"), I("V11"), I("V12"), I("Flag1"));
#endif
        } else if (n == "LoadVertices") {   // two words: the path, then count / buffer index / offset
            g.words.w0 = (uintptr_t)G_VTX_OTR_FILEPATH << 24;
            g.words.w1 = str(c->Attribute("Path"));
            dl.push_back(g);
            g.words.w0 = (uintptr_t)I("Count");
            g.words.w1 = (uintptr_t)((I("VertexBufferIndex") << 16) | I("VertexOffset"));
        } else if (n == "SetTextureImage") {
            const std::string p = path("Path");
            const uint32_t fmt = N("Format"), siz = N("Size", G_IM_SIZ_32b), width = I("Width");
            if (Segmented(p)) {
                g = { gsDPSetTextureImage(fmt, siz, width, std::stoul(p.substr(1), nullptr, 16) | 1) };
            } else {
                g = otrPath({ gsDPSetTextureImage(fmt, siz, width, 0) }, G_SETTIMG_OTR_FILEPATH, p);
            }
            dl.push_back(g);
            g = gsDPPipeSync();
        } else if (n == "SetTile") {
            g = gsDPSetTile(N("Format"), N("Size", G_IM_SIZ_32b), I("Line"), I("TMem"), I("Tile"), I("Palette"),
                            N("Cmt0") | N("Cmt1"), I("MaskT"), I("ShiftT"), N("Cms0") | N("Cms1"), I("MaskS"),
                            I("ShiftS"));
        } else if (n == "SetTileSize") {
            g = gsDPSetTileSize(I("T"), I("Uls"), I("Ult"), I("Lrs"), I("Lrt"));
        } else if (n == "SetOtherMode") {
            g = gsSPSetOtherMode(N("Cmd"), I("Sft"), I("Length"), (uint32_t)Flags(c));
        } else if (n == "LoadTextureBlock") {   // G_TX_NOMIRROR and G_TX_WRAP are 0
            const uint32_t fmt = I("Format"), siz = I("Size"), w = I("Width"), h = I("Height");
            const uint32_t cms = (c->Attribute("CMS_TXMirror") ? G_TX_MIRROR : 0) | (c->Attribute("CMS_TXClamp") ? G_TX_CLAMP : 0);
            const uint32_t cmt = (c->Attribute("CMT_TXMirror") ? G_TX_MIRROR : 0) | (c->Attribute("CMT_TXClamp") ? G_TX_CLAMP : 0);
            Gfx t[7] = {};
#define NSO_LTB(S) { Gfx x[7] = { gsDPLoadTextureBlock(0, fmt, G_IM_SIZ_##S, w, h, 0, cms, cmt, I("MaskS"), I("MaskT"), I("ShiftS"), I("ShiftT")) }; std::copy(x, x + 7, t); }
            if (siz == 0) NSO_LTB(4b) else if (siz == 1) NSO_LTB(8b) else if (siz == 2) NSO_LTB(16b) else if (siz == 3) NSO_LTB(32b)
            dl.push_back(otrPath({ gsDPSetTextureImage(fmt, siz, w, 0) }, G_SETTIMG_OTR_FILEPATH, path("Path")));
            dl.insert(dl.end(), t + 1, t + 7);
        } else if (n == "EndDisplayList") {
            g = gsSPEndDisplayList();
        } else if (n == "CullDisplayList") {
            g = gsSPCullDisplayList(I("Start"), I("End"));
        } else if (n == "ClipRatio") {   // then the PipeSync below, as the factory did
            Gfx t[4] = {};
            switch (I("Start")) {
#define NSO_CR(k) case k: { Gfx x[4] = { gsSPClipRatio(FRUSTRATIO_##k) }; std::copy(x, x + 4, t); } break;
                NSO_CR(1) NSO_CR(2) NSO_CR(3) NSO_CR(4) NSO_CR(5) NSO_CR(6)
            }
            dl.insert(dl.end(), t, t + 4);
        } else if (n == "JumpToDisplayList" || n == "CallDisplayList") {
            const std::string p = path("Path");
            const bool jump = n == "JumpToDisplayList";
            if (Segmented(p) && jump) {
                g = { gsSPBranchListOTRHash(std::stoul(p.substr(1), nullptr, 16) | 1) };
            } else if (Segmented(p)) {
                g = { gsSPDisplayList(std::stoul(p.substr(1), nullptr, 16) | 1) };
            } else if (jump) {
                g = gsSPBranchListOTRFilePath((char*)str(p.c_str()));
            } else {
                g = gsSPDisplayListOTRFilePath((char*)str(p.c_str()));
            }
        } else if (n == "ClearGeometryMode") {
            g = gsSPClearGeometryMode(Flags(c));
        } else if (n == "SetGeometryMode") {
            g = gsSPSetGeometryMode(Flags(c));
        } else if (n == "LightColor") {   // then the PipeSync below, as the factory did
            const uint32_t col = I("Col");
            Gfx t[2] = {};
            switch (I("N")) {
#define NSO_LC(k) case k: { Gfx x[2] = { gsSPLightColor(LIGHT_##k, col) }; std::copy(x, x + 2, t); } break;
                NSO_LC(1) NSO_LC(2) NSO_LC(3) NSO_LC(4) NSO_LC(5) NSO_LC(6) NSO_LC(7) NSO_LC(8)
            }
            dl.insert(dl.end(), t, t + 2);
        } else if (n == "SetRenderMode") {
            g = gsDPSetRenderMode(N("Mode1"), N("Mode2"));
        } else if (n == "PushShader" || n == "PopShader") {   // then the PipeSync below, as the factory did
            const char* shader = n == "PushShader" ? c->Attribute("Shader") : nullptr;
            Gfx t;
            t.words.w0 = (uintptr_t)_SHIFTL(n == "PushShader" ? G_PUSH_SHADER : G_POP_SHADER, 24, 8);
            t.words.w1 = shader ? str(shader) : 0;
            dl.push_back(t);
        } else {
            printf("DisplayListXML: Unknown node %s\n", n.c_str());
        }
        dl.push_back(g);
    }
    out->ptr = dl.data();
    return true;
}

/* NSO: the bytes of a resource, taken from the archive objects themselves instead of through ArchiveManager::LoadFile. The archives
 * are walked from the last one to the first: ArchiveManager::AddArchive overwrote mFileToArchive[hash] in list order, so the later
 * archive (a mod over mk64.o2r) wins, which is the same pick. The archive that has the path answers, even with a null (an empty
 * entry), as the manager's lookup did. Folder mods are Archive objects too, so they are found the same way. */
/* The walk itself, on a given manager: empty path or no manager is null; last archive that has CRC64(path) answers (a mod over
 * mk64.o2r, folder mods included), even with a null entry; no archive has it is null. Loads by the requested path instead of the
 * path stored under the hash (they differ only on a CRC64 collision). Only reads the archive list, so it cannot recurse into the
 * ResourceManager. Shared by LoadBytes and ResourceManager::LoadFileProcess. */
#if defined(NSO_RLGL_NO_AMGR_ARG)
std::shared_ptr<Ship::File> LoadBytesFrom(const std::string& path) {
#else
std::shared_ptr<Ship::File> LoadBytesFrom(const std::shared_ptr<Ship::ArchiveManager>& mgr, const std::string& path) {
#endif
#if defined(NSO_RLGL_ARCHIVEMANAGER_NULLGATE)   /* the previous check: no manager is null */
    if (path.empty() || mgr == nullptr) {
        return nullptr;
    }
#else
    if (path.empty()) {
        return nullptr;
    }
#endif
    const auto& archives = NsoRes::MountedArchives();   // the list NsoRes owns (was mgr->Archives())
    for (auto it = archives.rbegin(); it != archives.rend(); ++it) {
        if (*it != nullptr && (*it)->HasFile(path)) {
            return (*it)->LoadFile(path);
        }
    }
    return nullptr;
}

std::shared_ptr<Ship::File> LoadBytes(const std::string& path) {
#if defined(NSO_RLGL_ARCHIVEMANAGER)   /* the previous NsoLoadFromArchives walk; define this to bring it back */
    return NsoLoadFromArchives(Manager()->GetArchiveManager(), path);
#elif defined(NSO_RLGL_ARCHIVEMANAGER_LOADFILE)   /* the previous live body: ArchiveManager::LoadFile(path) */
    auto mgr = Manager()->GetArchiveManager();
    return mgr != nullptr ? mgr->LoadFile(path) : nullptr;
#else
#if defined(NSO_RLGL)
#if defined(NSO_RLGL_NO_AMGR_ARG)
    return LoadBytesFrom(path);   // the walk uses NsoRes::MountedArchives
#else
    return LoadBytesFrom(nullptr, path);   // the walk uses NsoRes::MountedArchives and ignores the manager
#endif
#else
    return LoadBytesFrom(Manager()->GetArchiveManager(), path);
#endif
#endif
}

Binary* LoadBinary(const std::string& path) {
    {
        std::lock_guard<std::mutex> lock(gMutex);
        auto it = gBinary.find(path);
        if (it != gBinary.end()) {
            return it->second.get();
        }
        if (gNot.count("b:" + path)) {
            return nullptr;
        }
    }
    auto file = LoadBytes(path);   // was Manager()->GetArchiveManager()->LoadFile(path)
    if (file && file->Buffer && !file->Buffer->empty() && (*file->Buffer)[0] == '<') {   // XML DisplayList / Vertex
        auto out = std::make_unique<Binary>();
        std::lock_guard<std::mutex> lock(gMutex);
        if (!ParseXml(*file->Buffer, out.get())) {
            gNot.insert("b:" + path);
            return nullptr;
        }
        auto& slot = gBinary[path];
        if (!slot) slot = std::move(out);
        return slot.get();
    }
    uint32_t type, version;
    if (!file || !Header(*file, &type, &version) || version != 0 ||
        (type != static_cast<uint32_t>(Fast::ResourceType::Vertex) &&
         type != static_cast<uint32_t>(Fast::ResourceType::DisplayList) &&
         type != static_cast<uint32_t>(Fast::ResourceType::Matrix) &&
         type != static_cast<uint32_t>(Fast::ResourceType::Light))) {
        std::lock_guard<std::mutex> lock(gMutex);
        gNot.insert("b:" + path);
        return nullptr;
    }
    const std::vector<char>& b = *file->Buffer;
    auto out = std::make_unique<Binary>();
    size_t pos = OTR_HEADER_SIZE;
    if (type == static_cast<uint32_t>(Fast::ResourceType::Vertex)) {
        if (pos + 4 > b.size()) return nullptr;
        const uint32_t count = U32(b, pos);
        pos += 4;
        if (pos + (size_t)count * sizeof(Vtx) > b.size()) return nullptr;
        out->vtx.resize(count);
        std::memcpy(out->vtx.data(), b.data() + pos, (size_t)count * sizeof(Vtx));   // 16 bytes each, as in the file
        out->ptr = out->vtx.data() ? (void*)out->vtx.data() : (void*)out->mtx.data();
    } else if (type == static_cast<uint32_t>(Fast::ResourceType::DisplayList)) {
        if (pos >= b.size()) return nullptr;
        const auto ucode = (UcodeHandlers)(int8_t)b[pos++];
        while (pos % 8 != 0) pos++;
        const int8_t end = Fast::GetEndOpcodeByUCode(ucode);
        for (;;) {
            if (pos + 8 > b.size()) return nullptr;
            Gfx g;
            g.words.w0 = U32(b, pos);
            g.words.w1 = U32(b, pos + 4);
            pos += 8;
            const int8_t op = (int8_t)(g.words.w0 >> 24);
            if (op == G_SETTIMG_OTR_HASH || op == G_DL_OTR_HASH || op == G_VTX_OTR_HASH || op == G_BRANCH_Z_OTR ||
                op == G_MARKER || op == G_MTX_OTR || op == G_MOVEMEM_OTR) {   // 128 bit commands: two words more
                out->gfx.push_back(g);
                if (pos + 8 > b.size()) return nullptr;
                g.words.w0 = U32(b, pos);
                g.words.w1 = U32(b, pos + 4);
                pos += 8;
            }
            out->gfx.push_back(g);
            if (op == end) break;
        }
        out->ptr = out->gfx.data();
    } else if (type == static_cast<uint32_t>(Fast::ResourceType::Matrix)) {
        if (pos + 64 > b.size()) return nullptr;
        std::memcpy(out->mtx.data(), b.data() + pos, 64);
        out->ptr = out->mtx.data();
    } else if (type == static_cast<uint32_t>(Fast::ResourceType::Light)) {
        if (pos + sizeof(Fast::LightEntry) > b.size()) return nullptr;
        out->raw.assign(b.begin() + pos, b.begin() + pos + sizeof(Fast::LightEntry));
        out->ptr = out->raw.data();
    } else {
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(gMutex);
    auto& slot = gBinary[path];
    if (!slot) slot = std::move(out);   // another thread may have been first: keep its pointers
    return slot.get();
}

std::shared_ptr<Ship::IResource> LoadTexture(const std::string& path) {
    {
        std::lock_guard<std::mutex> lock(gMutex);
        auto it = gTexture.find(path);
        if (it != gTexture.end()) {
            return it->second;
        }
        if (gNot.count("t:" + path)) {
            return nullptr;
        }
    }
    // auto archive = Manager()->GetArchiveManager();   // unused since LoadBytes
    auto initData = std::make_shared<Ship::ResourceInitData>();
    initData->Path = path;
    initData->Type = static_cast<uint32_t>(Fast::ResourceType::Texture);
    initData->IsCustom = false;
    initData->ByteOrder = Ship::Endianness::Little;

    std::shared_ptr<Fast::Texture> tex;
    for (const char* ext : { ".png", ".PNG", ".jpg", ".JPG", ".jpeg", ".JPEG", ".bmp", ".BMP" }) {   // a picture beside it wins
        auto img = LoadBytes(path + ext);   // was archive->LoadFile(path + ext)
        if (img && img->Buffer) {
            int w = 0, h = 0;
#if defined(NSO_RLGL_STBI)   /* the original; define this to bring it back */
            uint8_t* px = stbi_load_from_memory((const stbi_uc*)img->Buffer->data(), (int)img->Buffer->size(), &w, &h,
                                                nullptr, 4);
#else
            const bool jpeg = ext[1] == 'j' || ext[1] == 'J';   // .jpg .JPG .jpeg .JPEG: the host raylib cannot decode these
            uint8_t* px = jpeg ? stbi_load_from_memory((const stbi_uc*)img->Buffer->data(), (int)img->Buffer->size(), &w, &h,
                                                       nullptr, 4)
                               : NsoDecodeRgba(ext[1] == 'p' || ext[1] == 'P' ? ".png" : ".bmp", img->Buffer->data(),
                                               img->Buffer->size(), &w, &h);
#endif
            tex = std::make_shared<Fast::Texture>(initData);
            tex->ImageData = px;
            tex->Width = w;
            tex->Height = h;
            tex->Type = Fast::TextureType::RGBA32bpp;
            tex->ImageDataSize = w * h * 4;
            tex->Flags = TEX_FLAG_LOAD_AS_IMG;
            break;
        }
    }
    if (!tex) {
        auto file = LoadBytes(path);   // was archive->LoadFile(path)
        uint32_t type, version;
        if (!file || !Header(*file, &type, &version) || type != static_cast<uint32_t>(Fast::ResourceType::Texture) ||
            version > 1) {
            std::lock_guard<std::mutex> lock(gMutex);
            gNot.insert("t:" + path);
            return nullptr;
        }
        const std::vector<char>& b = *file->Buffer;
        const size_t fixed = version == 0 ? 16 : 28;   // V0: type w h size; V1: type w h flags hscale vscale size
        if (OTR_HEADER_SIZE + fixed > b.size()) return nullptr;
        size_t pos = OTR_HEADER_SIZE;
        tex = std::make_shared<Fast::Texture>(initData);
        tex->Type = (Fast::TextureType)U32(b, pos);
        tex->Width = U32(b, pos + 4);
        tex->Height = U32(b, pos + 8);
        pos += 12;
        if (version == 1) {
            tex->Flags = U32(b, pos);
            std::memcpy(&tex->HByteScale, b.data() + pos + 4, 4);
            std::memcpy(&tex->VPixelScale, b.data() + pos + 8, 4);
            pos += 12;
        }
        tex->ImageDataSize = U32(b, pos);
        pos += 4;
        if (pos + tex->ImageDataSize > b.size()) return nullptr;
        tex->mImageBuffer = file->Buffer;   // the pixels stay in the file's buffer: no copy
        tex->ImageData = (uint8_t*)b.data() + pos;
    }
    std::lock_guard<std::mutex> lock(gMutex);
    auto& slot = gTexture[path];
    if (!slot) slot = tex;
    return slot;
}
} // namespace

static void Trace(const char* kind, const char* path) {   // NSO_RES_TRACE=1: list what is left on the old ResourceManager
    static const bool on = getenv("NSO_RES_TRACE") != nullptr;
    static std::unordered_set<std::string> seen;
    if (on && seen.insert(std::string(kind) + path).second) {
        fprintf(stderr, "NSORES-FALLBACK %s %s\n", kind, path);
    }
}

#if defined(NSO_RLGL_NO_AMGR_ARG)
std::shared_ptr<Ship::IResource> LoadIdentified(const Ship::ResourceIdentifier& id, bool loadExact,
                                                std::shared_ptr<Ship::ResourceInitData> init);
#else
std::shared_ptr<Ship::IResource> LoadIdentified(const Ship::ResourceIdentifier& id, bool loadExact,
                                                std::shared_ptr<Ship::ResourceInitData> init,
                                                const std::shared_ptr<Ship::ArchiveManager>& archiveManager);
#endif

void* RawPointer(const char* path) {
    const std::string p = Clean(path);
    if (gAlt) {   // alt assets on: an alt/ copy wins, then the normal file, before the manager (no Texture/Vertex/DisplayList factory)
        if (Binary* b = LoadBinary("alt/" + p)) {
            return b->ptr;
        }
        if (auto t = LoadTexture("alt/" + p)) {
            return t->GetRawPointer();
        }
    }
    if (Binary* b = LoadBinary(p)) {
        return b->ptr;
    }
    if (auto t = LoadTexture(p)) {   // a texture asked for by pointer (palettes, tlut data)
        return t->GetRawPointer();
    }
    Trace("raw", path);
#if defined(NSO_RLGL_NO_AMGR_ARG)
    auto r = LoadIdentified(Ship::ResourceIdentifier(p, 0, nullptr), false, nullptr);   // the NsoRes cache keeps r alive
#else
    auto r = LoadIdentified(Ship::ResourceIdentifier(p, 0, nullptr), false, nullptr, nullptr);   // the NsoRes cache keeps r alive
#endif
    return r ? r->GetRawPointer() : nullptr;
}

void* BinaryPointer(const char* path) {
    const std::string p = Clean(path);
    if (gAlt) {   // alt assets on: an alt/ copy wins, otherwise read the normal file here (the manager has no DisplayList factory)
        if (Binary* b = LoadBinary("alt/" + p)) {
            return b->ptr;
        }
    }
    Binary* b = LoadBinary(p);
    return b ? b->ptr : nullptr;
}

const char* HashToCString(uint64_t crc) {
#if defined(NSO_RLGL_NO_AMGR_ARG)
    return NsoHashToCString(crc);
#elif defined(NSO_RLGL)
    return NsoHashToCString(nullptr, crc);
#else
    return NsoHashToCString(Manager()->GetArchiveManager(), crc);
#endif
}

std::shared_ptr<std::vector<std::string>> ListFiles(const std::string& searchMask) {
#if defined(NSO_RLGL_NO_AMGR_ARG)
    return NsoListFiles(searchMask);
#elif defined(NSO_RLGL)
    return NsoListFiles(nullptr, searchMask);
#else
    return NsoListFiles(Manager()->GetArchiveManager(), searchMask);
#endif
}

std::shared_ptr<std::vector<std::string>> ListDirectories(const std::string& searchMask) {
#if defined(NSO_RLGL_NO_AMGR_ARG)
    return NsoListDirectories(searchMask);
#elif defined(NSO_RLGL)
    return NsoListDirectories(nullptr, searchMask);
#else
    return NsoListDirectories(Manager()->GetArchiveManager(), searchMask);
#endif
}

bool HasFile(const std::string& path) {
#if defined(NSO_RLGL_NO_AMGR_ARG)
    return NsoHasFile(path);
#elif defined(NSO_RLGL)
    return NsoHasFile(nullptr, path);
#else
    return NsoHasFile(Manager()->GetArchiveManager(), path);
#endif
}

std::shared_ptr<Ship::Archive> ArchiveFromFile(const std::string& path) {
#if defined(NSO_RLGL_NO_AMGR_ARG)
    return NsoArchiveFromFile(path);
#elif defined(NSO_RLGL)
    return NsoArchiveFromFile(nullptr, path);
#else
    return NsoArchiveFromFile(Manager()->GetArchiveManager(), path);
#endif
}

std::vector<std::shared_ptr<Ship::Archive>>& MountedArchives() {
    static auto* list = new std::vector<std::shared_ptr<Ship::Archive>>();   // never destroyed; ~ArchiveManager clears it
    return *list;
}

void SetArchives(std::shared_ptr<std::vector<std::shared_ptr<Ship::Archive>>> archives) {
    /* Same sequence as ArchiveManager::SetArchives + ResetVirtualFileSystem + AddArchive, on the NsoRes-owned list. */
    auto& list = MountedArchives();
    list.clear();
    if (archives) {
        list = *archives;
    }
    auto copy = list;   // copy, then clear and re-add in order
    list.clear();
    for (const auto& archive : copy) {
        archive->Unload();
        archive->Load();
        if (!archive->IsLoaded()) {
            SPDLOG_WARN("Attempting to add unloaded Archive at {} to Archive Manager", archive->GetPath());
            continue;   // AddArchive returned nullptr, so the archive is not pushed
        }
        /* The valid-version set is empty in this build, so IsGameVersionValid is always true. */
        SPDLOG_INFO("Adding Archive {} to Archive Manager", archive->GetPath());
        list.push_back(archive);
    }
}

void MountArchives(const std::vector<std::string>& archivePaths) {
    /* The live raylib scan that was ArchiveManager::Init (the #else of NSO_RLGL_STDFS). Fresh archives are Load'd, not Unload'd first. */
    auto& list = MountedArchives();
    for (const auto& archivePath : archivePaths) {
        if (archivePath.empty()) {
            continue;
        }
        std::vector<std::string> files;
        if (DirectoryExists(archivePath.c_str())) {   // opendir, follows symlinks, as std::filesystem::is_directory
            NsoFilePathList dirList = LoadDirectoryFiles(archivePath.c_str());   // not recursive, as directory_iterator
            for (unsigned int i = 0; i < dirList.count; i++) {
                const char* entry = (dirList.paths != nullptr) ? dirList.paths[i] : nullptr;
                if (entry == nullptr) {
                    continue;
                }
                std::string item = entry;
                if (item.empty() || item[0] != '/') {   // LoadDirectoryFiles prepends dirPath; prefix cwd only if still relative
                    item = NsoMountAbsolute(item);
                }
                const std::string ext = NsoMountExtension(item);
                if (StringHelper::IEquals(ext, ".zip") || StringHelper::IEquals(ext, ".o2r")) {
                    files.push_back(item);
                }
            }
            UnloadDirectoryFiles(dirList);
        } else if (IsPathFile(archivePath.c_str())) {   // regular file; FileExists is also true for directories
            files.push_back(NsoMountAbsolute(archivePath));
        } else {
            SPDLOG_WARN("The archive at path {} does not exist", NsoMountAbsolute(archivePath));
        }
        for (const auto& f : files) {
            SPDLOG_INFO("Reading archive: {}", f);
            auto archive = std::make_shared<Ship::Archive>(f);   // a directly supplied regular file is o2r whatever its extension
            archive->MarkO2r();
            archive->Load();   // first load of a fresh archive: do not Unload first
            if (!archive->IsLoaded()) {
                SPDLOG_WARN("Attempting to add unloaded Archive at {} to Archive Manager", archive->GetPath());
                continue;
            }
            /* The valid-version set is empty in this build, so IsGameVersionValid is always true. */
            SPDLOG_INFO("Adding Archive {} to Archive Manager", archive->GetPath());
            list.push_back(archive);
        }
    }
}

std::shared_ptr<Ship::File> LoadFileBytes(const std::string& path) {
    return LoadBytes(path);   // public wrapper: same archive lookup as internal LoadBytes
}

void* RawPointer(uint64_t crc) {
    const char* name = HashToCString(crc);   // was Manager()->GetArchiveManager()->HashToCString(crc)
    return name ? RawPointer(name) : nullptr;
}

std::shared_ptr<Ship::IResource> LoadResource(const char* path) {
    const std::string p = Clean(path);
    if (gAlt) {   // alt assets on: an alt/ copy wins, then the normal file, before the manager (no Texture/Vertex/DisplayList factory)
        if (auto t = LoadTexture("alt/" + p)) {
            return t;
        }
        if (LoadBinary("alt/" + p)) {
            return nullptr;   // Vertex/DisplayList/Matrix/Light: NsoRes has the bytes, but not as an IResource
        }
    }
    if (auto t = LoadTexture(p)) {
        return t;
    }
    if (LoadBinary(p)) {
        return nullptr;   // same: do not ask the manager, which logs no factory for these types
    }
    Trace("load", path);
#if defined(NSO_RLGL_NO_AMGR_ARG)
    return LoadIdentified(Ship::ResourceIdentifier(p, 0, nullptr), false, nullptr);
#else
    return LoadIdentified(Ship::ResourceIdentifier(p, 0, nullptr), false, nullptr, nullptr);
#endif
}

#if !defined(NSO_RLGL)
void Unload(const char* path) {
    const std::string p = Clean(path);
    std::lock_guard<std::mutex> lock(gMutex);
    gBinary.erase(p);
    gTexture.erase(p);
    gNot.erase("b:" + p);
    gNot.erase("t:" + p);
}
#endif

void SetAltAssets(bool enabled) {
    gAlt = enabled;
}
} // namespace NsoRes
/* The ResourceManager and ResourceLoader of the RLGL build: one synchronous cache (path -> resource) and the
 * (format, type, version) -> factory table. The old ResourceManager.cpp / ResourceLoader.cpp stay under #else. */
namespace Ship {
ResourceIdentifier::ResourceIdentifier(const std::string& path, const uintptr_t owner, const std::shared_ptr<Archive> parent)
    : Path(path), Owner(owner), Parent(parent), mHash(CalculateHash()) {
}
ResourceIdentifier::ResourceIdentifier(std::string&& path, const uintptr_t owner, const std::shared_ptr<Archive> parent)
    : Path(std::move(path)), Owner(owner), Parent(parent), mHash(CalculateHash()) {
}
bool ResourceIdentifier::operator==(const ResourceIdentifier& rhs) const {
    return Owner == rhs.Owner && Path == rhs.Path && Parent == rhs.Parent;
}
size_t ResourceIdentifier::GetHash() const {
    return mHash;
}
size_t ResourceIdentifier::CalculateHash() {
    return std::hash<std::string>{}(Path) ^ (Owner * 31) ^ std::hash<void*>{}(Parent.get());
}
size_t ResourceIdentifierHash::operator()(const ResourceIdentifier& rcd) const {
    return rcd.GetHash();
}

} // namespace Ship
#include <map>
#include <tuple>
namespace NsoRes {
namespace {
std::map<std::tuple<uint32_t, uint32_t, uint32_t>, Importer>& Importers() {
    static std::map<std::tuple<uint32_t, uint32_t, uint32_t>, Importer> m;
    return m;
}
std::map<std::string, uint32_t>& ImporterTypes() {
    static std::map<std::string, uint32_t> m;
    return m;
}
} // namespace
void RegisterImporter(Importer importer, uint32_t format, const char* typeName, uint32_t type, uint32_t version) {
    ImporterTypes().emplace(typeName, type);
    Importers().emplace(std::make_tuple(format, type, version), std::move(importer));
}
#if !defined(NSO_RLGL)
void RegisterImporter(std::shared_ptr<Ship::ResourceFactory> factory, uint32_t format, const char* typeName,
                      uint32_t type, uint32_t version) {
    RegisterImporter(
        [factory = std::move(factory)](std::shared_ptr<Ship::File> file, std::shared_ptr<Ship::ResourceInitData> init) {
            return factory->ReadResource(file, init);
        },
        format, typeName, type, version);
}
#endif
namespace {
/* What ResourceFactoryBinary::FileHasValidFormatAndReader checked (same errors): binary format, BinaryReader reader. */
bool BinaryFileValid(const std::shared_ptr<Ship::File>& file, const std::shared_ptr<Ship::ResourceInitData>& initData) {
    if (initData->Format != RESOURCE_FORMAT_BINARY) {
        SPDLOG_ERROR("resource file format does not match factory format.");
        return false;
    }
    if (!std::holds_alternative<std::shared_ptr<Ship::BinaryReader>>(file->Reader)) {
        SPDLOG_ERROR("Failed to load resource: File has Reader ({} - {})", initData->Type, initData->Path);
        return false;
    }
    return true;
}
} // namespace
std::shared_ptr<Ship::IResource> ReadBlob(std::shared_ptr<Ship::File> file, std::shared_ptr<Ship::ResourceInitData> initData) {
    if (!BinaryFileValid(file, initData)) {
        return nullptr;
    }

    auto blob = std::make_shared<Ship::Blob>(initData);
    auto reader = std::get<std::shared_ptr<Ship::BinaryReader>>(file->Reader);

    uint32_t dataSize = reader->ReadUInt32();

    // Small zero-pad for N64 code that overreads by a few bytes
    // (e.g. compressed MIDI parser). Large audio DMA overreads are handled by
    // AudioDma_Clamp in osPiStartDma instead.
    constexpr uint32_t kBlobPadding = 16;
    blob->Data.reserve(dataSize + kBlobPadding);

    for (uint32_t i = 0; i < dataSize; i++) {
        blob->Data.push_back(reader->ReadUByte());
    }

    blob->Data.resize(dataSize + kBlobPadding, 0);

    return blob;
}
std::shared_ptr<Ship::IResource> ReadJson(std::shared_ptr<Ship::File> file, std::shared_ptr<Ship::ResourceInitData> initData) {
    if (!BinaryFileValid(file, initData)) {
        return nullptr;
    }

    auto json = std::make_shared<Ship::Json>(initData);
    auto reader = std::get<std::shared_ptr<Ship::BinaryReader>>(file->Reader);

    json->DataSize = file->Buffer->size();
    json->Data = nlohmann::json::parse(reader->ReadCString(), nullptr, true, true);

    return json;
}
std::shared_ptr<Ship::IResource> ReadShader(std::shared_ptr<Ship::File> file, std::shared_ptr<Ship::ResourceInitData> initData) {
    if (!BinaryFileValid(file, initData)) {
        return nullptr;
    }

    auto shader = std::make_shared<Ship::Shader>(initData);
    auto reader = std::get<std::shared_ptr<Ship::BinaryReader>>(file->Reader);

    shader->Data = reader->ReadCString();
    return shader;
}
Importer FindImporter(uint32_t format, uint32_t type, uint32_t version) {
    auto it = Importers().find(std::make_tuple(format, type, version));
    return it != Importers().end() ? it->second : Importer();
}
bool ImporterTypeByName(const std::string& typeName, uint32_t* type) {
    auto it = ImporterTypes().find(typeName);
    if (it == ImporterTypes().end()) {
        return false;
    }
    *type = it->second;
    return true;
}
std::shared_ptr<Ship::IResource> ReadResource(const std::string& filePath, std::shared_ptr<Ship::File> file,
                                              std::shared_ptr<Ship::ResourceInitData> init) {
    if (file == nullptr || file->Buffer == nullptr || file->Buffer->empty()) {
        return nullptr;
    }
    const std::vector<char>& b = *file->Buffer;
    std::shared_ptr<tinyxml2::XMLDocument> xml;
    if (b[0] == '<') {
        xml = std::make_shared<tinyxml2::XMLDocument>();
        if (xml->Parse(b.data(), b.size()) != tinyxml2::XML_SUCCESS) {
            SPDLOG_ERROR("NsoRes: bad XML in {}", filePath);
            return nullptr;
        }
    }
    if (init == nullptr) {   // no init data given: read it from the OTR header or the XML root
        init = std::make_shared<Ship::ResourceInitData>();
        init->Path = filePath;
        init->Format = xml ? RESOURCE_FORMAT_XML : RESOURCE_FORMAT_BINARY;
        init->ByteOrder = Ship::Endianness::Native;
        init->IsCustom = xml != nullptr;
        init->Id = 0;
        if (xml) {
            auto root = xml->FirstChildElement();
            if (root == nullptr) {
                return nullptr;
            }
            uint32_t t;
            if (!ImporterTypeByName(root->Name(), &t)) {   // under RLGL the type names live here, not on the loader
                t = static_cast<uint32_t>(Ship::ResourceType::None);
            }
            init->Type = t;
            init->ResourceVersion = root->IntAttribute("Version");
        } else {
            if (b.size() < OTR_HEADER_SIZE) {
                return nullptr;
            }
            init->ByteOrder = (Ship::Endianness)b[0];
            init->IsCustom = b[1] != 0;
            Ship::BinaryReader header(file->Buffer);
            header.SetEndianness(init->ByteOrder);
            header.Seek(4, Ship::SeekOffsetType::Start);
            init->Type = header.ReadUInt32();
            init->ResourceVersion = header.ReadUInt32();
            init->Id = header.ReadUInt64();
            file->BufferOffset = OTR_HEADER_SIZE;
        }
    }
    if (init->Format == RESOURCE_FORMAT_XML) {
        file->Reader = xml;
    } else {
        auto reader = std::make_shared<Ship::BinaryReader>(file->Buffer, file->BufferOffset);
        reader->SetEndianness(init->ByteOrder);
        file->Reader = reader;
    }
    if (auto imp = FindImporter(init->Format, init->Type, (uint32_t)init->ResourceVersion)) {
        return imp(file, init);
    }
    SPDLOG_ERROR("NsoRes: no factory for type 0x{:X} v{} ({})", init->Type, init->ResourceVersion, filePath);
    return nullptr;
}
namespace {
std::mutex gResCacheMutex;   // own mutex for the IResource cache; never held across ReadResource (factories load children)
std::unordered_map<Ship::ResourceIdentifier, std::shared_ptr<Ship::IResource>, Ship::ResourceIdentifierHash>&
ResCache() {
    static std::unordered_map<Ship::ResourceIdentifier, std::shared_ptr<Ship::IResource>,
                              Ship::ResourceIdentifierHash>
        m;
    return m;
}
} // namespace
/* The identifier load pipeline of the old ResourceManager::LoadResourceProcess: __OTR__ strip, texture/binary block,
 * alt/ copy, cache, then the archive bytes and ReadResource. gAlt is the same flag as the manager's alt switch
 * (SetAltAssetsEnabled sets both). */
#if defined(NSO_RLGL_NO_AMGR_ARG)
std::shared_ptr<Ship::IResource> LoadIdentified(const Ship::ResourceIdentifier& id, bool loadExact,
                                                std::shared_ptr<Ship::ResourceInitData> init) {
#else
std::shared_ptr<Ship::IResource> LoadIdentified(const Ship::ResourceIdentifier& id, bool loadExact,
                                                std::shared_ptr<Ship::ResourceInitData> init,
                                                const std::shared_ptr<Ship::ArchiveManager>& archiveManager) {
#endif
    if (strncmp(id.Path.c_str(), "__OTR__", 7) == 0) {
#if defined(NSO_RLGL_NO_AMGR_ARG)
        return LoadIdentified({ id.Path.substr(7), id.Owner, id.Parent }, loadExact, init);
#else
        return LoadIdentified({ id.Path.substr(7), id.Owner, id.Parent }, loadExact, init, archiveManager);
#endif
    }
    if (!loadExact && gAlt && !id.Path.starts_with(Ship::IResource::gAltAssetPrefix)) {
        if (auto t = LoadTexture(Ship::IResource::gAltAssetPrefix + id.Path)) {
            return t;
        }
        if (LoadBinary(Ship::IResource::gAltAssetPrefix + id.Path)) {
            return nullptr;
        }
    }
    if (auto t = LoadTexture(id.Path)) {
        return t;
    }
    if (LoadBinary(id.Path)) {
        return nullptr;
    }
    if (!loadExact && gAlt && !id.Path.starts_with(Ship::IResource::gAltAssetPrefix)) {
#if defined(NSO_RLGL_NO_AMGR_ARG)
        if (auto alt = LoadIdentified({ Ship::IResource::gAltAssetPrefix + id.Path, id.Owner, id.Parent }, true, init)) {
#else
        if (auto alt = LoadIdentified({ Ship::IResource::gAltAssetPrefix + id.Path, id.Owner, id.Parent }, true, init,
                                      archiveManager)) {
#endif
            return alt;
        }
    }
    {
        std::lock_guard<std::mutex> lock(gResCacheMutex);
        auto it = ResCache().find(id);
        if (it != ResCache().end() && it->second != nullptr && !it->second->IsDirty()) {
            return it->second;
        }
    }
#if defined(NSO_RLGL_NO_AMGR_ARG)
    auto file = id.Parent ? id.Parent->LoadFile(id.Path) : LoadBytesFrom(id.Path);
#else
    auto file = id.Parent ? id.Parent->LoadFile(id.Path) : LoadBytesFrom(archiveManager, id.Path);
#endif
    auto resource = ReadResource(id.Path, file, init);   // no lock: factories load children
    if (resource != nullptr) {
        std::lock_guard<std::mutex> lock(gResCacheMutex);
        ResCache().insert_or_assign(id, resource);
    }
    return resource;
}
std::shared_ptr<Ship::IResource> LoadArchiveResource(const std::string& path, const std::shared_ptr<Ship::Archive>& parent,
                                                     bool loadExact, std::shared_ptr<Ship::ResourceInitData> init) {
#if defined(NSO_RLGL_NO_AMGR_ARG)
    return LoadIdentified(Ship::ResourceIdentifier(path, 0, parent), loadExact, init);
#else
    return LoadIdentified(Ship::ResourceIdentifier(path, 0, parent), loadExact, init, nullptr);
#endif
}
#if !defined(NSO_RLGL)
size_t EraseCached(const Ship::ResourceIdentifier& id) {
    std::lock_guard<std::mutex> lock(gResCacheMutex);
    return ResCache().erase(id);
}
#endif
} // namespace NsoRes
namespace Ship {

#if !defined(NSO_RLGL)   /* NSO: the ResourceLoader and ResourceManager methods are not used by the RLGL build (NsoRes owns the pipeline) */
ResourceLoader::ResourceLoader() {
#if !defined(NSO_RLGL)
    RegisterResourceFactory(std::make_shared<ResourceFactoryBinaryJsonV0>(), RESOURCE_FORMAT_BINARY, "Json",
                            static_cast<uint32_t>(ResourceType::Json), 0);
    RegisterResourceFactory(std::make_shared<ResourceFactoryBinaryShaderV0>(), RESOURCE_FORMAT_BINARY, "Shader",
                            static_cast<uint32_t>(ResourceType::Shader), 0);
#endif
}
ResourceLoader::~ResourceLoader() {
}
bool ResourceLoader::RegisterResourceFactory(std::shared_ptr<ResourceFactory> factory, uint32_t format,
                                             std::string typeName, uint32_t type, uint32_t version) {
    mResourceTypes.emplace(typeName, type);
    return mFactories.emplace(ResourceFactoryKey{ format, type, version }, factory).second;
}
uint32_t ResourceLoader::GetResourceType(const std::string& type) {
    auto it = mResourceTypes.find(type);
    return it != mResourceTypes.end() ? it->second : static_cast<uint32_t>(ResourceType::None);
}
std::shared_ptr<IResource> ResourceLoader::LoadResource(std::string filePath, std::shared_ptr<File> file,
                                                        std::shared_ptr<ResourceInitData> init) {
    return NsoRes::ReadResource(filePath, file, init);
}

ResourceManager::ResourceManager() {
}
ResourceManager::~ResourceManager() {
#if !defined(NSO_RLGL_ARCHIVEMANAGER_CTOR)
    NsoRes::MountedArchives().clear();   // was cleared by ~ArchiveManager, which is no longer constructed
#endif
}
void ResourceManager::Init(const std::vector<std::string>& archivePaths, const std::unordered_set<uint32_t>& validHashes,
                           int32_t) {
#if defined(NSO_RLGL)
    NsoRes::RegisterImporter(std::make_shared<ResourceFactoryBinaryJsonV0>(), RESOURCE_FORMAT_BINARY, "Json",
                             static_cast<uint32_t>(ResourceType::Json), 0);
    NsoRes::RegisterImporter(std::make_shared<ResourceFactoryBinaryShaderV0>(), RESOURCE_FORMAT_BINARY, "Shader",
                             static_cast<uint32_t>(ResourceType::Shader), 0);
#else
    mResourceLoader = std::make_shared<ResourceLoader>();
#endif
#if defined(NSO_RLGL_ARCHIVEMANAGER_CTOR)   /* the previous: construct the manager (its destructor cleared the NsoRes list) */
    mArchiveManager = std::make_shared<ArchiveManager>();
#endif
#if defined(NSO_RLGL_ARCHIVEMANAGER_RMINIT)   /* the previous: ArchiveManager::Init ran the mount scan */
    mArchiveManager->Init(archivePaths, validHashes);
#else
    (void)validHashes;   // Engine passes {}; the valid-version set stays empty
    NsoRes::MountArchives(archivePaths);   // do not also call mArchiveManager->Init, or archives would be mounted twice
#endif
}
bool ResourceManager::IsLoaded() {
#if defined(NSO_RLGL_ARCHIVEMANAGER_RMINIT)
    return mArchiveManager != nullptr && mArchiveManager->IsLoaded();
#elif defined(NSO_RLGL_ARCHIVEMANAGER_CTOR)
    return mArchiveManager != nullptr && !NsoRes::MountedArchives().empty();
#else
    return !NsoRes::MountedArchives().empty();   // no ArchiveManager; a missing archive leaves the list empty
#endif
}
#if defined(NSO_RLGL_ARCHIVEMANAGER)   /* the previous NsoLoadFromArchives walk; define this to bring it back */
std::shared_ptr<File> ResourceManager::LoadFileProcess(const std::string& filePath) {
    return NsoLoadFromArchives(mArchiveManager, filePath);
}
std::shared_ptr<File> ResourceManager::LoadFileProcess(const ResourceIdentifier& id) {
    return id.Parent ? id.Parent->LoadFile(id.Path) : NsoLoadFromArchives(mArchiveManager, id.Path);
}
#elif defined(NSO_RLGL_ARCHIVEMANAGER_LOADFILE)   /* the previous live bodies: ArchiveManager::LoadFile */
std::shared_ptr<File> ResourceManager::LoadFileProcess(const std::string& filePath) {
    return mArchiveManager != nullptr ? mArchiveManager->LoadFile(filePath) : nullptr;
}
std::shared_ptr<File> ResourceManager::LoadFileProcess(const ResourceIdentifier& id) {
    return id.Parent ? id.Parent->LoadFile(id.Path)
                     : (mArchiveManager != nullptr ? mArchiveManager->LoadFile(id.Path) : nullptr);
}
#else
std::shared_ptr<File> ResourceManager::LoadFileProcess(const std::string& filePath) {
    return NsoRes::LoadBytesFrom(mArchiveManager, filePath);   // the archive-object walk LoadBytes uses
}
std::shared_ptr<File> ResourceManager::LoadFileProcess(const ResourceIdentifier& id) {
    return id.Parent ? id.Parent->LoadFile(id.Path) : NsoRes::LoadBytesFrom(mArchiveManager, id.Path);
}
#endif
std::shared_ptr<IResource> ResourceManager::LoadResourceProcess(const ResourceIdentifier& id, bool loadExact,
                                                                std::shared_ptr<ResourceInitData> init) {
#if defined(NSO_RLGL)   /* NSO: the pipeline and the IResource cache live in NsoRes (LoadIdentified) */
    return NsoRes::LoadIdentified(id, loadExact, init, mArchiveManager);
#else
    if (OtrSignatureCheck(id.Path.c_str())) {
        return LoadResourceProcess({ id.Path.substr(7), id.Owner, id.Parent }, loadExact, init);
    }
#if defined(NSO_RLGL)   /* NSO: textures and binaries have no factory; resolve them here so direct LoadResourceProcess callers do not log no factory */
    if (!loadExact && NsoRes::gAlt && !id.Path.starts_with(IResource::gAltAssetPrefix)) {
        if (auto t = NsoRes::LoadTexture(IResource::gAltAssetPrefix + id.Path)) {
            return t;
        }
        if (NsoRes::LoadBinary(IResource::gAltAssetPrefix + id.Path)) {
            return nullptr;
        }
    }
    if (auto t = NsoRes::LoadTexture(id.Path)) {
        return t;
    }
    if (NsoRes::LoadBinary(id.Path)) {
        return nullptr;
    }
#endif
    if (!loadExact && mAltAssetsEnabled && !id.Path.starts_with(IResource::gAltAssetPrefix)) {
        if (auto alt = LoadResourceProcess({ IResource::gAltAssetPrefix + id.Path, id.Owner, id.Parent }, true, init)) {
            return alt;
        }
    }
    {
        std::lock_guard<std::mutex> lock(mMutex);
        auto it = mResourceCache.find(id);
        if (it != mResourceCache.end() && std::holds_alternative<std::shared_ptr<IResource>>(it->second)) {
            auto cached = std::get<std::shared_ptr<IResource>>(it->second);
            if (cached != nullptr && !cached->IsDirty()) {
                return cached;
            }
        }
    }
#if defined(NSO_RLGL)
    auto resource = NsoRes::ReadResource(id.Path, LoadFileProcess(id), init);   // no lock: factories load children
#else
    auto resource = mResourceLoader->LoadResource(id.Path, LoadFileProcess(id), init);   // no lock: factories load children
#endif
    if (resource != nullptr) {
        std::lock_guard<std::mutex> lock(mMutex);
        mResourceCache.insert_or_assign(id, resource);
    }
    return resource;
#endif
}
std::shared_ptr<IResource> ResourceManager::LoadResourceProcess(const std::string& filePath, bool loadExact,
                                                                std::shared_ptr<ResourceInitData> init) {
#if defined(NSO_RLGL)
    auto parent = mDefaultCacheArchive;
    if (parent == nullptr && init != nullptr && init->Parent) {   // SceneManager minimap puts the track archive on init
        parent = init->Parent;
    }
    return LoadResourceProcess({ filePath, mDefaultCacheOwner, parent }, loadExact, init);
#else
    return LoadResourceProcess({ filePath, mDefaultCacheOwner, mDefaultCacheArchive }, loadExact, init);
#endif
}
std::shared_ptr<IResource> ResourceManager::LoadResource(const ResourceIdentifier& id, bool loadExact,
                                                         std::shared_ptr<ResourceInitData> init) {
    return LoadResourceProcess(id, loadExact, init);
}
std::shared_ptr<IResource> ResourceManager::LoadResource(const std::string& filePath, bool loadExact,
                                                         std::shared_ptr<ResourceInitData> init) {
#if defined(NSO_RLGL)
    auto parent = mDefaultCacheArchive;
    if (parent == nullptr && init != nullptr && init->Parent) {   // SceneManager minimap puts the track archive on init
        parent = init->Parent;
    }
    return LoadResourceProcess({ filePath, mDefaultCacheOwner, parent }, loadExact, init);
#else
    return LoadResourceProcess({ filePath, mDefaultCacheOwner, mDefaultCacheArchive }, loadExact, init);
#endif
}
std::shared_ptr<IResource> ResourceManager::LoadResource(uint64_t crc, bool loadExact,
                                                         std::shared_ptr<ResourceInitData> init) {
#if defined(NSO_RLGL_ARCHIVEMANAGER)   /* the previous NsoHashToCString walk; define this to bring it back */
    const char* path = NsoHashToCString(mArchiveManager, crc);
#elif defined(NSO_RLGL_ARCHIVEMANAGER_HASH)   /* the previous live body: ArchiveManager::HashToCString */
    const char* path = mArchiveManager != nullptr ? mArchiveManager->HashToCString(crc) : nullptr;
#else
    const char* path = NsoHashToCString(mArchiveManager, crc);   // null manager is nullptr; later archive wins
#endif
    return path ? LoadResource(std::string(path), loadExact, init) : nullptr;
}
std::shared_ptr<ArchiveManager> ResourceManager::GetArchiveManager() {
    return mArchiveManager;
}
std::shared_ptr<ResourceLoader> ResourceManager::GetResourceLoader() {
    return mResourceLoader;
}
size_t ResourceManager::UnloadResource(const ResourceIdentifier& id) {
    NsoRes::Unload(id.Path.c_str());
#if defined(NSO_RLGL)
    std::lock_guard<std::mutex> lock(mMutex);
    return NsoRes::EraseCached(id) + mResourceCache.erase(id);
#else
    std::lock_guard<std::mutex> lock(mMutex);
    return mResourceCache.erase(id);
#endif
}
size_t ResourceManager::UnloadResource(const std::string& filePath) {
    return UnloadResource({ filePath, mDefaultCacheOwner, mDefaultCacheArchive });
}
bool ResourceManager::OtrSignatureCheck(const char* fileName) {
    return strncmp(fileName, "__OTR__", 7) == 0;
}
void ResourceManager::SetAltAssetsEnabled(bool isEnabled) {
    NsoRes::SetAltAssets(isEnabled);
    mAltAssetsEnabled = isEnabled;
}
size_t ResourceManager::GetResourceSize(const char* name) {
    auto r = LoadResource(std::string(name));
    return r ? r->GetPointerSize() : 0;
}
size_t ResourceManager::GetResourceSize(uint64_t crc) {
    auto r = LoadResource(crc);
    return r ? r->GetPointerSize() : 0;
}
bool ResourceManager::GetResourceIsCustom(const char* name) {
    auto r = LoadResource(std::string(name));
    return r && r->GetInitData()->IsCustom;
}
bool ResourceManager::GetResourceIsCustom(uint64_t crc) {
    auto r = LoadResource(crc);
    return r && r->GetInitData()->IsCustom;
}
void* ResourceManager::GetResourceRawPointer(const char* name) {
    auto r = LoadResource(std::string(name));
    return r ? r->GetRawPointer() : nullptr;
}
void* ResourceManager::GetResourceRawPointer(uint64_t crc) {
    auto r = LoadResource(crc);
    return r ? r->GetRawPointer() : nullptr;
}
std::shared_ptr<std::vector<std::shared_ptr<IResource>>> ResourceManager::LoadResources(const std::string& searchMask) {
    auto out = std::make_shared<std::vector<std::shared_ptr<IResource>>>();
#if defined(NSO_RLGL_ARCHIVEMANAGER_LISTFILES)   /* the previous live body: ArchiveManager::ListFiles with a null guard */
    if (mArchiveManager == nullptr) {
        return out;
    }
    for (const auto& path : *mArchiveManager->ListFiles(searchMask)) {
        out->push_back(LoadResource(path));
    }
#else
    for (const auto& path : *NsoListFiles(mArchiveManager, searchMask)) {   // empty list when the manager is null
        out->push_back(LoadResource(path));
    }
#endif
    return out;
}
void ResourceManager::DirtyResources(const std::string& searchMask) {
#if defined(NSO_RLGL_ARCHIVEMANAGER_LISTFILES)   /* the previous live body: ArchiveManager::ListFiles with a null guard */
    if (mArchiveManager == nullptr) {
        return;
    }
    for (const auto& path : *mArchiveManager->ListFiles(searchMask)) {
        UnloadResource(path);   // the next load reads it again
    }
#else
    for (const auto& path : *NsoListFiles(mArchiveManager, searchMask)) {
        UnloadResource(path);   // the next load reads it again
    }
#endif
}
void ResourceManager::UnloadResources(const std::string& searchMask) {
    DirtyResources(searchMask);
}
#if defined(NSO_RLGL_WRITES)   /* NSO: no caller is linked (the scene editor writes through it); set this to bring the body back */
bool ResourceManager::WriteResource(const ResourceIdentifier& id, const std::vector<uint8_t>& data, bool unloadFile) {
    auto archive = id.Parent ? id.Parent : mArchiveManager->GetArchiveFromFile(id.Path);
    if (!archive || !mArchiveManager->WriteFile(archive, id.Path, data)) {
        return false;
    }
    if (unloadFile) {
        UnloadResource(id);
    }
    return true;
}
#else
bool ResourceManager::WriteResource(const ResourceIdentifier& id, const std::vector<uint8_t>& data, bool unloadFile) {
    return false;
}
#endif
#endif   // !NSO_RLGL
} // namespace Ship

/* NSO: Fast::Texture methods used to live in Texture.cpp; defining them here
 * supplies the destructor and vtable so Texture.cpp.o is not pulled into the module. */
namespace Fast {
Texture::Texture() : Resource(std::shared_ptr<Ship::ResourceInitData>()) {
}

uint8_t* Texture::GetPointer() {
    return ImageData;
}

size_t Texture::GetPointerSize() {
    return ImageDataSize;
}

Texture::~Texture() {
    if (ImageData != nullptr && !mImageBuffer) {
        delete[] ImageData;
    }
}
} // namespace Fast

/* NSO: Ship::IResource methods used to live in Resource.cpp; defining them here
 * supplies the destructor and vtable so Resource.cpp.o is not pulled into the module. */
namespace Ship {
IResource::IResource(std::shared_ptr<ResourceInitData> initData) : mInitData(initData) {
}

IResource::~IResource() {
    SPDLOG_TRACE("Resource Unloaded: {}\n", GetInitData()->Path);
}

bool IResource::IsDirty() {
    return mIsDirty;
}

void IResource::Dirty() {
    mIsDirty = true;
}

std::shared_ptr<ResourceInitData> IResource::GetInitData() {
    return mInitData;
}
} // namespace Ship

/* NSO: the resource bridge, was resourcebridge.cpp; defined here so resourcebridge.cpp.o is not pulled. */
#include "libultraship/bridge/resourcebridge.h"
#include "ship/utils/StrHash64.h"
#include "ship/window/Window.h"
std::shared_ptr<Ship::IResource> ResourceLoad(const char* name) {
#if defined(NSO_RLGL)
    return NsoRes::LoadResource(name);   // Textures from NsoRes, anything else on to LoadIdentified
#else
    return Ship::Context::GetRawInstance()->GetResourceManager()->LoadResource(name);
#endif
}

#if !defined(NSO_RLGL)
std::shared_ptr<Ship::IResource> ResourceLoad(uint64_t crc) {
    return Ship::Context::GetRawInstance()->GetResourceManager()->LoadResource(crc);
}
#endif

extern "C" {

#if !defined(NSO_RLGL)
uint64_t ResourceGetCrcByName(const char* name) {
    return CRC64(name);
}
#endif

const char* ResourceGetNameByCrc(uint64_t crc) {
#if defined(NSO_RLGL)
    return NsoRes::HashToCString(crc);   // was ArchiveManager::HashToCString
#else
    return Ship::Context::GetRawInstance()->GetResourceManager()->GetArchiveManager()->HashToCString(crc);
#endif
}

size_t ResourceGetSizeByName(const char* name) {
#if defined(NSO_RLGL)
    auto r = NsoRes::LoadArchiveResource(name, nullptr, false, nullptr);   // same LoadIdentified as GetResourceSize
    return r ? r->GetPointerSize() : 0;
#else
    return Ship::Context::GetRawInstance()->GetResourceManager()->GetResourceSize(name);
#endif
}

#if !defined(NSO_RLGL)
size_t ResourceGetSizeByCrc(uint64_t crc) {
    return Ship::Context::GetRawInstance()->GetResourceManager()->GetResourceSize(crc);
}
#endif

#if !defined(NSO_RLGL)
uint8_t ResourceGetIsCustomByName(const char* name) {
    return Ship::Context::GetRawInstance()->GetResourceManager()->GetResourceIsCustom(name);
}
#endif

#if !defined(NSO_RLGL)
uint8_t ResourceGetIsCustomByCrc(uint64_t crc) {
    return Ship::Context::GetRawInstance()->GetResourceManager()->GetResourceIsCustom(crc);
}
#endif

void* ResourceGetDataByName(const char* name) {
#if defined(NSO_RLGL)
    return NsoRes::RawPointer(name);
#else
    return Ship::Context::GetRawInstance()->GetResourceManager()->GetResourceRawPointer(name);
#endif
}

void* ResourceGetDataByCrc(uint64_t crc) {
#if defined(NSO_RLGL)
    return NsoRes::RawPointer(crc);
#else
    return Ship::Context::GetRawInstance()->GetResourceManager()->GetResourceRawPointer(crc);
#endif
}

uint16_t ResourceGetTexWidthByName(const char* name) {
    const auto res = std::static_pointer_cast<Fast::Texture>(ResourceLoad(name));

    if (res != nullptr) {
        return res->Width;
    }

    SPDLOG_ERROR("Given texture path is a non-existent resource");
    return -1;
}

#if !defined(NSO_RLGL)
uint16_t ResourceGetTexWidthByCrc(uint64_t crc) {
    const auto res = std::static_pointer_cast<Fast::Texture>(ResourceLoad(crc));

    if (res != nullptr) {
        return res->Width;
    }

    SPDLOG_ERROR("Given texture path is a non-existent resource");
    return -1;
}
#endif

uint16_t ResourceGetTexHeightByName(const char* name) {
    const auto res = std::static_pointer_cast<Fast::Texture>(ResourceLoad(name));

    if (res != nullptr) {
        return res->Height;
    }

    SPDLOG_ERROR("Given texture path is a non-existent resource");
    return -1;
}

#if !defined(NSO_RLGL)
uint16_t ResourceGetTexHeightByCrc(uint64_t crc) {
    const auto res = std::static_pointer_cast<Fast::Texture>(ResourceLoad(crc));

    if (res != nullptr) {
        return res->Height;
    }

    SPDLOG_ERROR("Given texture path is a non-existent resource");
    return -1;
}
#endif

size_t ResourceGetTexSizeByName(const char* name) {
    const auto res = std::static_pointer_cast<Fast::Texture>(ResourceLoad(name));

    if (res != nullptr) {
        return res->ImageDataSize;
    }

    SPDLOG_ERROR("Given texture path is a non-existent resource");
    return -1;
}

#if !defined(NSO_RLGL)
size_t ResourceGetTexSizeByCrc(uint64_t crc) {
    const auto res = std::static_pointer_cast<Fast::Texture>(ResourceLoad(crc));

    if (res != nullptr) {
        return res->ImageDataSize;
    }

    SPDLOG_ERROR("Given texture path is a non-existent resource");
    return -1;
}
#endif

#if !defined(NSO_RLGL)
void ResourceGetGameVersions(uint32_t* versions, size_t versionsSize, size_t* versionsCount) {
    auto list = Ship::Context::GetRawInstance()->GetResourceManager()->GetArchiveManager()->GetGameVersions();
    memcpy(versions, list.data(), std::min(versionsSize, list.size() * sizeof(uint32_t)));
    *versionsCount = list.size();
}
#endif

#if !defined(NSO_RLGL)
void ResourceLoadDirectoryAsync(const char* name) {
    Ship::Context::GetRawInstance()->GetResourceManager()->LoadResourcesAsync(name);
}
#endif

#if !defined(NSO_RLGL)
uint32_t ResourceHasGameVersion(uint32_t hash) {
    auto list = Ship::Context::GetRawInstance()->GetResourceManager()->GetArchiveManager()->GetGameVersions();
    return std::find(list.begin(), list.end(), hash) != list.end();
}
#endif

#if !defined(NSO_RLGL)
void ResourceLoadDirectory(const char* name) {
    Ship::Context::GetRawInstance()->GetResourceManager()->LoadResources(name);
}
#endif

#if !defined(NSO_RLGL)
void ResourceDirtyDirectory(const char* name) {
    Ship::Context::GetRawInstance()->GetResourceManager()->DirtyResources(name);
}
#endif

void ResourceDirtyByName(const char* name) {
    auto resource = ResourceLoad(name);

    if (resource != nullptr) {
        resource->Dirty();
    }
}

#if !defined(NSO_RLGL)
void ResourceDirtyByCrc(uint64_t crc) {
    auto resource = ResourceLoad(crc);

    if (resource != nullptr) {
        resource->Dirty();
    }
}
#endif

#if !defined(NSO_RLGL)
void ResourceUnloadByName(const char* name) {
    Ship::Context::GetRawInstance()->GetResourceManager()->UnloadResource(name);
}

void ResourceUnloadByCrc(uint64_t crc) {
    ResourceUnloadByName(ResourceGetNameByCrc(crc));
}
#endif

#if !defined(NSO_RLGL)
void ResourceUnloadDirectory(const char* name) {
    Ship::Context::GetRawInstance()->GetResourceManager()->UnloadResources(name);
}
#endif

#if !defined(NSO_RLGL)
uint32_t IsResourceManagerLoaded() {
    return Ship::Context::GetRawInstance()->GetResourceManager()->IsLoaded();
}
#endif
}

/* NSO: was in BinaryReader.cpp; BinaryReader methods plus the Stream::GetBaseAddress and MemoryStream
 * definitions so BinaryReader.cpp.o is not pulled. Not inside extern "C". */
#if defined(NSO_RLGL)   /* NSO: was in Stream.cpp; defined here so Stream.cpp.o is not linked. A Stream member can read protected mBaseAddress. */
#if !defined(NSO_RLGL)   /* NSO: BinaryReader reads the file buffer directly, so no Stream/MemoryStream is built under NSO_RLGL */
uint64_t Ship::Stream::GetBaseAddress() {
    return mBaseAddress;
}

/* NSO: was in MemoryStream.cpp; defining the Stream overrides here supplies
 * the MemoryStream vtable and Stream typeinfo so MemoryStream.cpp.o is not pulled. */
#ifndef _MSC_VER
#define memcpy_s(dest, destSize, source, sourceSize) memcpy(dest, source, destSize)
#endif

Ship::MemoryStream::MemoryStream() {
    mBuffer = std::make_shared<std::vector<char>>();
    // mBuffer.reserve(1024 * 16);
    mBufferSize = 0;
    mBaseAddress = 0;
}

#if !defined(NSO_RLGL)   /* NSO: only the non-RLGL Archive::Load version parse and BinaryReader(char*, size) used this */
Ship::MemoryStream::MemoryStream(char* nBuffer, size_t nBufferSize) : MemoryStream() {
    mBuffer = std::make_shared<std::vector<char>>(nBuffer, nBuffer + nBufferSize);
    mBufferSize = nBufferSize;
    mBaseAddress = 0;
}
#endif

Ship::MemoryStream::MemoryStream(std::shared_ptr<std::vector<char>> buffer) : MemoryStream() {
    mBuffer = buffer;
    mBufferSize = buffer->size();
    mBaseAddress = 0;
}

Ship::MemoryStream::MemoryStream(std::shared_ptr<std::vector<char>> buffer, size_t offset) : MemoryStream() {
    mBuffer = buffer;
    mBufferSize = buffer->size();
    mBaseAddress = offset;
}

Ship::MemoryStream::~MemoryStream() {
}

uint64_t Ship::MemoryStream::GetLength() {
    return mBuffer->size();
}

void Ship::MemoryStream::Seek(int32_t offset, SeekOffsetType seekType) {
    if (seekType == SeekOffsetType::Start) {
        mBaseAddress = offset;
    } else if (seekType == SeekOffsetType::Current) {
        mBaseAddress += offset;
    } else if (seekType == SeekOffsetType::End) {
        mBaseAddress = mBufferSize - 1 - offset;
    }
}

std::unique_ptr<char[]> Ship::MemoryStream::Read(size_t length) {
    std::unique_ptr<char[]> result = std::make_unique<char[]>(length);

    memcpy_s(result.get(), length, &mBuffer->at(mBaseAddress), length);
    mBaseAddress += length;

    return result;
}

void Ship::MemoryStream::Read(char* dest, size_t length) {
    memcpy_s(dest, length, &mBuffer->at(mBaseAddress), length);
    mBaseAddress += length;
}

int8_t Ship::MemoryStream::ReadByte() {
    return mBuffer->at(mBaseAddress++);
}

void Ship::MemoryStream::Write(char* srcBuffer, size_t length) {
    if (mBaseAddress + length >= mBuffer->size()) {
        mBuffer->resize(mBaseAddress + length);
        mBufferSize += length;
    }

    memcpy_s(&((*mBuffer)[mBaseAddress]), length, srcBuffer, length);
    mBaseAddress += length;
}

void Ship::MemoryStream::WriteByte(int8_t value) {
    if (mBaseAddress >= mBuffer->size()) {
        mBuffer->resize(mBaseAddress + 1);
        mBufferSize = mBaseAddress;
    }

    mBuffer->at(mBaseAddress++) = value;
}

std::vector<char> Ship::MemoryStream::ToVector() {
    return *mBuffer;
}

void Ship::MemoryStream::Flush() {
}

void Ship::MemoryStream::Close() {
}
#endif
#endif

#if defined(NSO_RLGL)   /* NSO: BinaryReader over the file buffer; the same reads and bounds (vector::at) the MemoryStream gave */
namespace {
/* MemoryStream::Read(char*, length): memcpy from at(pos), then advance */
inline void BufRead(std::vector<char>& buffer, uint64_t& pos, char* dest, size_t length) {
    memcpy(dest, &buffer.at(pos), length);
    pos += length;
}
/* MemoryStream::ReadByte */
inline int8_t BufReadByte(std::vector<char>& buffer, uint64_t& pos) {
    return buffer.at(pos++);
}
} // namespace

Ship::BinaryReader::BinaryReader(std::shared_ptr<std::vector<char>> buffer, size_t offset)
    : mBuffer(std::move(buffer)), mPos(offset) {
}

void Ship::BinaryReader::SetEndianness(Endianness endianness) {
    this->mEndianness = endianness;
}

void Ship::BinaryReader::Seek(int32_t offset, SeekOffsetType seekType) {
    if (seekType == SeekOffsetType::Start) {
        mPos = offset;
    } else if (seekType == SeekOffsetType::Current) {
        mPos += offset;
    } else if (seekType == SeekOffsetType::End) {
        mPos = mBuffer->size() - 1 - offset;
    }
}

void Ship::BinaryReader::Read(char* buffer, int32_t length) {
    BufRead(*mBuffer, mPos, buffer, length);
}

char Ship::BinaryReader::ReadChar() {
    return (char)BufReadByte(*mBuffer, mPos);
}

int16_t Ship::BinaryReader::ReadInt16() {
    int16_t result = 0;
    BufRead(*mBuffer, mPos, (char*)&result, sizeof(int16_t));
    if (mEndianness != Endianness::Native) {
        result = BSWAP16(result);
    }

    return result;
}

int32_t Ship::BinaryReader::ReadInt32() {
    int32_t result = 0;

    BufRead(*mBuffer, mPos, (char*)&result, sizeof(int32_t));

    if (mEndianness != Endianness::Native) {
        result = BSWAP32(result);
    }

    return result;
}

uint8_t Ship::BinaryReader::ReadUByte() {
    return (uint8_t)BufReadByte(*mBuffer, mPos);
}

uint16_t Ship::BinaryReader::ReadUInt16() {
    uint16_t result = 0;

    BufRead(*mBuffer, mPos, (char*)&result, sizeof(uint16_t));

    if (mEndianness != Endianness::Native) {
        result = BSWAP16(result);
    }

    return result;
}

uint32_t Ship::BinaryReader::ReadUInt32() {
    uint32_t result = 0;

    BufRead(*mBuffer, mPos, (char*)&result, sizeof(uint32_t));

    if (mEndianness != Endianness::Native) {
        result = BSWAP32(result);
    }

    return result;
}

uint64_t Ship::BinaryReader::ReadUInt64() {
    uint64_t result = 0;

    BufRead(*mBuffer, mPos, (char*)&result, sizeof(uint64_t));

    if (mEndianness != Endianness::Native) {
        result = BSWAP64(result);
    }

    return result;
}

float Ship::BinaryReader::ReadFloat() {
    float result = NAN;

    BufRead(*mBuffer, mPos, (char*)&result, sizeof(float));

    if (mEndianness != Endianness::Native) {
        float tmp;
        char* dst = (char*)&tmp;
        char* src = (char*)&result;
        dst[3] = src[0];
        dst[2] = src[1];
        dst[1] = src[2];
        dst[0] = src[3];
        result = tmp;
    }

    if (std::isnan(result)) {
        throw std::runtime_error("BinaryReader::ReadFloat(): Error reading stream");
    }

    return result;
}

std::string Ship::BinaryReader::ReadString() {
    std::string res;
    int numChars = ReadInt32();
    for (int i = 0; i < numChars; i++) {
        res += ReadChar();
    }
    return res;
}

std::string Ship::BinaryReader::ReadCString() {
    std::string res;

    unsigned char c = 0;
    do {
        if (mPos >= mBuffer->size()) {
            break;
        }

        c = ReadChar();
        res += c;
    } while (c != '\0');

    return res;
}
#endif

/* NSO: was in BlobFactory.cpp, ShaderFactory.cpp, and JsonFactory.cpp; defining them here
 * so those archive members are not pulled. Not inside extern "C". */
namespace Ship {
#if !defined(NSO_RLGL)   /* NSO: Blob, Json and Shader are NsoRes importer functions (NsoRes::ReadBlob/ReadJson/ReadShader) */
std::shared_ptr<Ship::IResource>
ResourceFactoryBinaryBlobV0::ReadResource(std::shared_ptr<Ship::File> file,
                                          std::shared_ptr<Ship::ResourceInitData> initData) {
    if (!FileHasValidFormatAndReader(file, initData)) {
        return nullptr;
    }

    auto blob = std::make_shared<Blob>(initData);
    auto reader = std::get<std::shared_ptr<Ship::BinaryReader>>(file->Reader);

    uint32_t dataSize = reader->ReadUInt32();

    // Small zero-pad for N64 code that overreads by a few bytes
    // (e.g. compressed MIDI parser). Large audio DMA overreads are handled by
    // AudioDma_Clamp in osPiStartDma instead.
    constexpr uint32_t kBlobPadding = 16;
    blob->Data.reserve(dataSize + kBlobPadding);

    for (uint32_t i = 0; i < dataSize; i++) {
        blob->Data.push_back(reader->ReadUByte());
    }

    blob->Data.resize(dataSize + kBlobPadding, 0);

    return blob;
}
#endif

#if defined(NSO_RLGL)   /* NSO: was in Blob.cpp; defining them here supplies the vtable so Blob.cpp.o is not pulled */
Blob::Blob() : Resource(std::shared_ptr<Ship::ResourceInitData>()) {
}

void* Blob::GetPointer() {
    return Data.data();
}

size_t Blob::GetPointerSize() {
    return Data.size() * sizeof(uint8_t);
}

#if !defined(NSO_RLGL)   /* NSO: was in ResourceFactoryBinary.cpp; the key function. NsoRes::BinaryFileValid does this check. */
bool ResourceFactoryBinary::FileHasValidFormatAndReader(std::shared_ptr<File> file,
                                                        std::shared_ptr<Ship::ResourceInitData> initData) {
    if (initData->Format != RESOURCE_FORMAT_BINARY) {
        SPDLOG_ERROR("resource file format does not match factory format.");
        return false;
    }

    if (!std::holds_alternative<std::shared_ptr<BinaryReader>>(file->Reader)) {
        SPDLOG_ERROR("Failed to load resource: File has Reader ({} - {})", initData->Type, initData->Path);
        return false;
    }

    return true;
};
#endif
#endif
#if !defined(NSO_RLGL)
std::shared_ptr<IResource>
ResourceFactoryBinaryShaderV0::ReadResource(std::shared_ptr<File> file,
                                            std::shared_ptr<Ship::ResourceInitData> initData) {
    if (!FileHasValidFormatAndReader(file, initData)) {
        return nullptr;
    }

    auto shader = std::make_shared<Shader>(initData);
    auto reader = std::get<std::shared_ptr<BinaryReader>>(file->Reader);

    shader->Data = reader->ReadCString();
    return shader;
}
#endif

#if defined(NSO_RLGL)   /* NSO: was in Shader.cpp; defining them here supplies the vtable so Shader.cpp.o is not pulled */
Shader::Shader() : Resource(std::shared_ptr<ResourceInitData>()) {
}

void* Shader::GetPointer() {
    return &Data;
}

size_t Shader::GetPointerSize() {
    return Data.size();
}
#endif
#if !defined(NSO_RLGL)
std::shared_ptr<IResource> ResourceFactoryBinaryJsonV0::ReadResource(std::shared_ptr<File> file,
                                                                     std::shared_ptr<Ship::ResourceInitData> initData) {
    if (!FileHasValidFormatAndReader(file, initData)) {
        return nullptr;
    }

    auto json = std::make_shared<Json>(initData);
    auto reader = std::get<std::shared_ptr<BinaryReader>>(file->Reader);

    json->DataSize = file->Buffer->size();
    json->Data = nlohmann::json::parse(reader->ReadCString(), nullptr, true, true);

    return json;
}
#endif

#if defined(NSO_RLGL)   /* NSO: was in Json.cpp; defining them here supplies the vtable so Json.cpp.o is not pulled */
Json::Json() : Resource(std::shared_ptr<ResourceInitData>()) {
}

void* Json::GetPointer() {
    return &Data;
}

size_t Json::GetPointerSize() {
    return DataSize * sizeof(char);
}
#endif
} // namespace Ship

#include "ship/resource/archive/FolderArchive.h"

#if defined(NSO_RLGL)   /* NSO: was in glob.c; defining it here so glob.c.o is not pulled */
// This has been borrowed from the dual MIT/GPL licensed glob module from the Linux kernel under the MIT license.
// See https://github.com/torvalds/linux/blob/d1bd5fa07667fcc3e38996ec42aef98761f23039/lib/glob.c

/**
 * glob_match - Shell-style pattern matching, like !fnmatch(pat, str, 0)
 * @pat: Shell-style pattern to match, e.g. "*.[ch]".
 * @str: String to match.  The pattern must match the entire string.
 *
 * Perform shell-style glob matching, returning true (1) if the match
 * succeeds, or false (0) if it fails.  Equivalent to !fnmatch(@pat, @str, 0).
 *
 * Pattern metacharacters are ?, *, [ and \.
 * (And, inside character classes, !, - and ].)
 *
 * This is small and simple implementation intended for device blacklists
 * where a string is matched against a number of patterns.  Thus, it
 * does not preprocess the patterns.  It is non-recursive, and run-time
 * is at most quadratic: strlen(@str)*strlen(@pat).
 *
 * An example of the worst case is glob_match("*aaaaa", "aaaaaaaaaa");
 * it takes 6 passes over the pattern before matching the string.
 *
 * Like !fnmatch(@pat, @str, 0) and unlike the shell, this does NOT
 * treat / or leading . specially; it isn't actually used for pathnames.
 *
 * Note that according to glob(7) (and unlike bash), character classes
 * are complemented by a leading !; this does not support the regex-style
 * [^a-z] syntax.
 *
 * An opening bracket without a matching close is matched literally.
 */
extern "C" {
bool glob_match(char const* pat, char const* str) {
    /*
     * Backtrack to previous * on mismatch and retry starting one
     * character later in the string.  Because * matches all characters
     * (no exception for /), it can be easily proved that there's
     * never a need to backtrack multiple levels.
     */
    char const *back_pat = NULL, *back_str = NULL;

    /*
     * Loop over each token (character or class) in pat, matching
     * it against the remaining unmatched tail of str.  Return false
     * on mismatch, or true after matching the trailing nul bytes.
     */
    for (;;) {
        unsigned char c = *str++;
        unsigned char d = *pat++;

        switch (d) {
            case '?': /* Wildcard: anything but nul */
                if (c == '\0')
                    return false;
                break;
            case '*':             /* Any-length wildcard */
                if (*pat == '\0') /* Optimize trailing * case */
                    return true;
                back_pat = pat;
                back_str = --str; /* Allow zero-length match */
                break;
            case '[': { /* Character class */
                bool match = false, inverted = (*pat == '!');
                char const* cls = pat + inverted;
                unsigned char a = *cls++;

                /*
                 * Iterate over each span in the character class.
                 * A span is either a single character a, or a
                 * range a-b.  The first span may begin with ']'.
                 */
                do {
                    unsigned char b = a;

                    if (a == '\0') /* Malformed */
                        goto literal;

                    if (cls[0] == '-' && cls[1] != ']') {
                        b = cls[1];

                        if (b == '\0')
                            goto literal;

                        cls += 2;
                        /* Any special action if a > b? */
                    }
                    match |= (a <= c && c <= b);
                } while ((a = *cls++) != ']');

                if (match == inverted)
                    goto backtrack;
                pat = cls;
            } break;
            case '\\':
                d = *pat++;
#ifndef _WIN32
                __attribute__((fallthrough));
#endif
                // fallthrough;
            default: /* Literal character */
            literal:
                if (c == d) {
                    if (d == '\0')
                        return true;
                    break;
                }
            backtrack:
                if (c == '\0' || !back_pat)
                    return false; /* No point continuing */
                /* Try again from last *, one character later in str. */
                pat = back_pat;
                str = ++back_str;
                break;
        }
    }
}
}
#endif

#if defined(NSO_RLGL)   /* NSO: was in StrHash64.cpp; defining CRC64 here so StrHash64.cpp.o is not pulled */
/*
 * Below are the various copyright notices from the original source.
 * <http://www.mirrorservice.org/sites/download.sourceforge.net/pub/
 *	sourceforge/l/li/libcore/libcore_0.22.7.tar.gz/libcore/lib/hash/Crc.cpp>
 *
 * The source has be substationally modified:
 *	1. Unneeded code has been deleted.
 *	2. The code was converted from C++ to C.
 *	3. Routines optimized for hashing were added.
 */
///////////////////////////////////////////////////////////////////////////////////
//
//  Copyright (c) 2006 Anton Samokhvalov
//
//  Permission is hereby  granted, free of charge, to any person obtaining a copy
//  of this software and associated documentation files (the "Software"), to deal
//  in the Software without  restriction, including without limitation the rights
//  to use, copy, modify,  merge,  publish,  distribute,  sublicense, and/or sell
//  copies  of  the  Software,  and  to  permit  persons  to whom the Software is
//  furnished to do so, subject to the following conditions:
//
//  The  above copyright notice and  this permission  notice shall be included in
//  all copies or substantial portions of the Software.
//
//  THE SOFTWARE IS PROVIDED  "AS IS",  WITHOUT WARRANTY  OF ANY KIND, EXPRESS OR
//  IMPLIED,  INCLUDING BUT  NOT LIMITED TO  THE WARRANTIES  OF  MERCHANTABILITY,
//  FITNESS FOR A PARTICULAR  PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL THE
//  AUTHORS  OR  COPYRIGHT  HOLDERS  BE  LIABLE  FOR  ANY CLAIM, DAMAGES OR OTHER
//  LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
//  OUT OF OR IN  CONNECTION  WITH THE  SOFTWARE OR THE USE OR  OTHER DEALINGS IN
//  THE SOFTWARE.
//
///////////////////////////////////////////////////////////////////////////////////
/*
        [To some parts of this code]
*/
/*
  Copyright (C) 1995-2004 Jean-loup Gailly and Mark Adler
  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.
  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely, subject to the following restrictions:
  1. The origin of this software must not be misrepresented; you must not
         claim that you wrote the original software. If you use this software
         in a product, an acknowledgment in the product documentation would be
         appreciated but is not required.
  2. Altered source versions must be plainly marked as such, and must not be
         misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
  Jean-loup Gailly        Mark Adler
  jloup@gzip.org          madler@alumni.caltech.edu
*/
/*
        [To some parts of this code]
*/
/*
 Copyright (c) 2003, Dominik Reichl <dominik.reichl@t-online.de>
 All rights reserved.
 LICENSE TERMS
 Redistribution and use in source and binary forms, with or without
 modification, are permitted provided that the following conditions are met:
 * Redistributions of source code must retain the above copyright notice, this
       list of conditions and the following disclaimer.
 * Redistributions in binary form must reproduce the above copyright notice,
       this list of conditions and the following disclaimer in the documentation
       and/or other materials provided with the distribution.
 * Neither the name of ReichlSoft nor the names of its contributors may be used
       to endorse or promote products derived from this software without specific
       prior written permission.
 DISCLAIMER
 THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE LIABLE
 FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
 SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
 CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
 OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
*/

#include <stdint.h>

#define u8 uint8_t
#define u16 uint16_t
#define u32 uint32_t
#define u64 uint64_t
#define unint uint32_t

#define INITIAL_CRC64 0xffffffffffffffffULL

#define CONST64(n) n##ull
static const u64 CRC64_Table[256] = {
    CONST64(0x0000000000000000), CONST64(0x42f0e1eba9ea3693), CONST64(0x85e1c3d753d46d26), CONST64(0xc711223cfa3e5bb5),
    CONST64(0x493366450e42ecdf), CONST64(0x0bc387aea7a8da4c), CONST64(0xccd2a5925d9681f9), CONST64(0x8e224479f47cb76a),
    CONST64(0x9266cc8a1c85d9be), CONST64(0xd0962d61b56fef2d), CONST64(0x17870f5d4f51b498), CONST64(0x5577eeb6e6bb820b),
    CONST64(0xdb55aacf12c73561), CONST64(0x99a54b24bb2d03f2), CONST64(0x5eb4691841135847), CONST64(0x1c4488f3e8f96ed4),
    CONST64(0x663d78ff90e185ef), CONST64(0x24cd9914390bb37c), CONST64(0xe3dcbb28c335e8c9), CONST64(0xa12c5ac36adfde5a),
    CONST64(0x2f0e1eba9ea36930), CONST64(0x6dfeff5137495fa3), CONST64(0xaaefdd6dcd770416), CONST64(0xe81f3c86649d3285),
    CONST64(0xf45bb4758c645c51), CONST64(0xb6ab559e258e6ac2), CONST64(0x71ba77a2dfb03177), CONST64(0x334a9649765a07e4),
    CONST64(0xbd68d2308226b08e), CONST64(0xff9833db2bcc861d), CONST64(0x388911e7d1f2dda8), CONST64(0x7a79f00c7818eb3b),
    CONST64(0xcc7af1ff21c30bde), CONST64(0x8e8a101488293d4d), CONST64(0x499b3228721766f8), CONST64(0x0b6bd3c3dbfd506b),
    CONST64(0x854997ba2f81e701), CONST64(0xc7b97651866bd192), CONST64(0x00a8546d7c558a27), CONST64(0x4258b586d5bfbcb4),
    CONST64(0x5e1c3d753d46d260), CONST64(0x1cecdc9e94ace4f3), CONST64(0xdbfdfea26e92bf46), CONST64(0x990d1f49c77889d5),
    CONST64(0x172f5b3033043ebf), CONST64(0x55dfbadb9aee082c), CONST64(0x92ce98e760d05399), CONST64(0xd03e790cc93a650a),
    CONST64(0xaa478900b1228e31), CONST64(0xe8b768eb18c8b8a2), CONST64(0x2fa64ad7e2f6e317), CONST64(0x6d56ab3c4b1cd584),
    CONST64(0xe374ef45bf6062ee), CONST64(0xa1840eae168a547d), CONST64(0x66952c92ecb40fc8), CONST64(0x2465cd79455e395b),
    CONST64(0x3821458aada7578f), CONST64(0x7ad1a461044d611c), CONST64(0xbdc0865dfe733aa9), CONST64(0xff3067b657990c3a),
    CONST64(0x711223cfa3e5bb50), CONST64(0x33e2c2240a0f8dc3), CONST64(0xf4f3e018f031d676), CONST64(0xb60301f359dbe0e5),
    CONST64(0xda050215ea6c212f), CONST64(0x98f5e3fe438617bc), CONST64(0x5fe4c1c2b9b84c09), CONST64(0x1d14202910527a9a),
    CONST64(0x93366450e42ecdf0), CONST64(0xd1c685bb4dc4fb63), CONST64(0x16d7a787b7faa0d6), CONST64(0x5427466c1e109645),
    CONST64(0x4863ce9ff6e9f891), CONST64(0x0a932f745f03ce02), CONST64(0xcd820d48a53d95b7), CONST64(0x8f72eca30cd7a324),
    CONST64(0x0150a8daf8ab144e), CONST64(0x43a04931514122dd), CONST64(0x84b16b0dab7f7968), CONST64(0xc6418ae602954ffb),
    CONST64(0xbc387aea7a8da4c0), CONST64(0xfec89b01d3679253), CONST64(0x39d9b93d2959c9e6), CONST64(0x7b2958d680b3ff75),
    CONST64(0xf50b1caf74cf481f), CONST64(0xb7fbfd44dd257e8c), CONST64(0x70eadf78271b2539), CONST64(0x321a3e938ef113aa),
    CONST64(0x2e5eb66066087d7e), CONST64(0x6cae578bcfe24bed), CONST64(0xabbf75b735dc1058), CONST64(0xe94f945c9c3626cb),
    CONST64(0x676dd025684a91a1), CONST64(0x259d31cec1a0a732), CONST64(0xe28c13f23b9efc87), CONST64(0xa07cf2199274ca14),
    CONST64(0x167ff3eacbaf2af1), CONST64(0x548f120162451c62), CONST64(0x939e303d987b47d7), CONST64(0xd16ed1d631917144),
    CONST64(0x5f4c95afc5edc62e), CONST64(0x1dbc74446c07f0bd), CONST64(0xdaad56789639ab08), CONST64(0x985db7933fd39d9b),
    CONST64(0x84193f60d72af34f), CONST64(0xc6e9de8b7ec0c5dc), CONST64(0x01f8fcb784fe9e69), CONST64(0x43081d5c2d14a8fa),
    CONST64(0xcd2a5925d9681f90), CONST64(0x8fdab8ce70822903), CONST64(0x48cb9af28abc72b6), CONST64(0x0a3b7b1923564425),
    CONST64(0x70428b155b4eaf1e), CONST64(0x32b26afef2a4998d), CONST64(0xf5a348c2089ac238), CONST64(0xb753a929a170f4ab),
    CONST64(0x3971ed50550c43c1), CONST64(0x7b810cbbfce67552), CONST64(0xbc902e8706d82ee7), CONST64(0xfe60cf6caf321874),
    CONST64(0xe224479f47cb76a0), CONST64(0xa0d4a674ee214033), CONST64(0x67c58448141f1b86), CONST64(0x253565a3bdf52d15),
    CONST64(0xab1721da49899a7f), CONST64(0xe9e7c031e063acec), CONST64(0x2ef6e20d1a5df759), CONST64(0x6c0603e6b3b7c1ca),
    CONST64(0xf6fae5c07d3274cd), CONST64(0xb40a042bd4d8425e), CONST64(0x731b26172ee619eb), CONST64(0x31ebc7fc870c2f78),
    CONST64(0xbfc9838573709812), CONST64(0xfd39626eda9aae81), CONST64(0x3a28405220a4f534), CONST64(0x78d8a1b9894ec3a7),
    CONST64(0x649c294a61b7ad73), CONST64(0x266cc8a1c85d9be0), CONST64(0xe17dea9d3263c055), CONST64(0xa38d0b769b89f6c6),
    CONST64(0x2daf4f0f6ff541ac), CONST64(0x6f5faee4c61f773f), CONST64(0xa84e8cd83c212c8a), CONST64(0xeabe6d3395cb1a19),
    CONST64(0x90c79d3fedd3f122), CONST64(0xd2377cd44439c7b1), CONST64(0x15265ee8be079c04), CONST64(0x57d6bf0317edaa97),
    CONST64(0xd9f4fb7ae3911dfd), CONST64(0x9b041a914a7b2b6e), CONST64(0x5c1538adb04570db), CONST64(0x1ee5d94619af4648),
    CONST64(0x02a151b5f156289c), CONST64(0x4051b05e58bc1e0f), CONST64(0x87409262a28245ba), CONST64(0xc5b073890b687329),
    CONST64(0x4b9237f0ff14c443), CONST64(0x0962d61b56fef2d0), CONST64(0xce73f427acc0a965), CONST64(0x8c8315cc052a9ff6),
    CONST64(0x3a80143f5cf17f13), CONST64(0x7870f5d4f51b4980), CONST64(0xbf61d7e80f251235), CONST64(0xfd913603a6cf24a6),
    CONST64(0x73b3727a52b393cc), CONST64(0x31439391fb59a55f), CONST64(0xf652b1ad0167feea), CONST64(0xb4a25046a88dc879),
    CONST64(0xa8e6d8b54074a6ad), CONST64(0xea16395ee99e903e), CONST64(0x2d071b6213a0cb8b), CONST64(0x6ff7fa89ba4afd18),
    CONST64(0xe1d5bef04e364a72), CONST64(0xa3255f1be7dc7ce1), CONST64(0x64347d271de22754), CONST64(0x26c49cccb40811c7),
    CONST64(0x5cbd6cc0cc10fafc), CONST64(0x1e4d8d2b65facc6f), CONST64(0xd95caf179fc497da), CONST64(0x9bac4efc362ea149),
    CONST64(0x158e0a85c2521623), CONST64(0x577eeb6e6bb820b0), CONST64(0x906fc95291867b05), CONST64(0xd29f28b9386c4d96),
    CONST64(0xcedba04ad0952342), CONST64(0x8c2b41a1797f15d1), CONST64(0x4b3a639d83414e64), CONST64(0x09ca82762aab78f7),
    CONST64(0x87e8c60fded7cf9d), CONST64(0xc51827e4773df90e), CONST64(0x020905d88d03a2bb), CONST64(0x40f9e43324e99428),
    CONST64(0x2cffe7d5975e55e2), CONST64(0x6e0f063e3eb46371), CONST64(0xa91e2402c48a38c4), CONST64(0xebeec5e96d600e57),
    CONST64(0x65cc8190991cb93d), CONST64(0x273c607b30f68fae), CONST64(0xe02d4247cac8d41b), CONST64(0xa2dda3ac6322e288),
    CONST64(0xbe992b5f8bdb8c5c), CONST64(0xfc69cab42231bacf), CONST64(0x3b78e888d80fe17a), CONST64(0x7988096371e5d7e9),
    CONST64(0xf7aa4d1a85996083), CONST64(0xb55aacf12c735610), CONST64(0x724b8ecdd64d0da5), CONST64(0x30bb6f267fa73b36),
    CONST64(0x4ac29f2a07bfd00d), CONST64(0x08327ec1ae55e69e), CONST64(0xcf235cfd546bbd2b), CONST64(0x8dd3bd16fd818bb8),
    CONST64(0x03f1f96f09fd3cd2), CONST64(0x41011884a0170a41), CONST64(0x86103ab85a2951f4), CONST64(0xc4e0db53f3c36767),
    CONST64(0xd8a453a01b3a09b3), CONST64(0x9a54b24bb2d03f20), CONST64(0x5d45907748ee6495), CONST64(0x1fb5719ce1045206),
    CONST64(0x919735e51578e56c), CONST64(0xd367d40ebc92d3ff), CONST64(0x1476f63246ac884a), CONST64(0x568617d9ef46bed9),
    CONST64(0xe085162ab69d5e3c), CONST64(0xa275f7c11f7768af), CONST64(0x6564d5fde549331a), CONST64(0x279434164ca30589),
    CONST64(0xa9b6706fb8dfb2e3), CONST64(0xeb46918411358470), CONST64(0x2c57b3b8eb0bdfc5), CONST64(0x6ea7525342e1e956),
    CONST64(0x72e3daa0aa188782), CONST64(0x30133b4b03f2b111), CONST64(0xf7021977f9cceaa4), CONST64(0xb5f2f89c5026dc37),
    CONST64(0x3bd0bce5a45a6b5d), CONST64(0x79205d0e0db05dce), CONST64(0xbe317f32f78e067b), CONST64(0xfcc19ed95e6430e8),
    CONST64(0x86b86ed5267cdbd3), CONST64(0xc4488f3e8f96ed40), CONST64(0x0359ad0275a8b6f5), CONST64(0x41a94ce9dc428066),
    CONST64(0xcf8b0890283e370c), CONST64(0x8d7be97b81d4019f), CONST64(0x4a6acb477bea5a2a), CONST64(0x089a2aacd2006cb9),
    CONST64(0x14dea25f3af9026d), CONST64(0x562e43b4931334fe), CONST64(0x913f6188692d6f4b), CONST64(0xd3cf8063c0c759d8),
    CONST64(0x5dedc41a34bbeeb2), CONST64(0x1f1d25f19d51d821), CONST64(0xd80c07cd676f8394), CONST64(0x9afce626ce85b507)
};

uint64_t update_crc64(const void* buf, unint len, u64 crc) {
    const u8* b = (const u8*)buf;
    unint i;
    for (i = 0; i < len; i++) {
        crc = CRC64_Table[(u8)(crc >> 56) ^ *b++] ^ (crc << 8);
    }
    return ~crc;
}

u64 crc64(const void* buf, unint len) {
    return update_crc64(buf, len, INITIAL_CRC64);
}

u64 CRC64(const char* t) {
    u64 crc = INITIAL_CRC64;
    const u8* s = (const u8*)t;
    while (*s) {
        crc = CRC64_Table[(u8)(crc >> 56) ^ *s++] ^ (crc << 8);
    }
    return crc;
}

#undef u8
#undef u16
#undef u32
#undef u64
#undef unint
#undef INITIAL_CRC64
#undef CONST64
#endif

#if defined(NSO_RLGL)   /* NSO: was in luslog.cpp; defining lusprintf here so luslog.cpp.o is not pulled (the game imports it) */
#include <cstdarg>
#include <cstdio>
extern "C" {
void luslog(const char* file, int32_t line, int32_t logLevel, const char* msg) {
    std::string str(msg);
    spdlog::level::level_enum lvl = (spdlog::level::level_enum)logLevel;
    auto loc = spdlog::source_loc{ file, line, SPDLOG_FUNCTION };

    spdlog::default_logger_raw()->log(loc, lvl, str);
}

void lusprintf(const char* file, int32_t line, int32_t logLevel, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    char buffer[4096];

    vsnprintf(buffer, sizeof(buffer), fmt, args);
    luslog(file, line, logLevel, buffer);
}
}
#endif

namespace Ship {
Archive::Archive(const std::string& path)
#if defined(NSO_RLGL)   /* NSO: no version or manifest members under NSO_RLGL */
    : mIsLoaded(false), mPath(path) {
#else
    : mIsLoaded(false), mIsSigned(false), mIsChecksumValid(false), mHasGameVersion(false), mGameVersion(0xFFFFFFFF),
      mManifest(), mPath(path) {
#endif
    mHashes = std::make_shared<std::unordered_map<uint64_t, std::string>>();
}

Archive::~Archive() {
    SPDLOG_TRACE("destruct archive: {}", GetPath());
#if defined(NSO_RLGL)   /* NSO: was ~O2rArchive's Close(); nsozip_close is null-safe */
    nsozip_close(mNz);
    mNz = nullptr;
#endif
}

#if !defined(NSO_RLGL)
bool Archive::operator==(const Archive& rhs) const {
    return mPath == rhs.mPath;
}
#endif

void Archive::Load() {
#if defined(NSO_RLGL)   /* NSO: no version/manifest parse; loaded is just whether Open() succeeded */
    bool opened = Open();
    SetLoaded(opened);
    if (!opened) {
        Unload();
    }
#else
    bool opened = Open();

    auto t = LoadFile("version");
    bool isGameVersionValid = false;
    if (t != nullptr && t->IsLoaded) {
        mHasGameVersion = true;
        auto stream = std::make_shared<MemoryStream>(t->Buffer->data(), t->Buffer->size());
        auto reader = std::make_shared<BinaryReader>(stream);
        Endianness endianness = (Endianness)reader->ReadUByte();
        reader->SetEndianness(endianness);
        SetGameVersion(reader->ReadUInt32());
#if defined(NSO_RLGL_ARCHIVE_VERSIONCHECK)   /* the previous ArchiveManager check; define this to bring it back */
        isGameVersionValid =
            Context::GetRawInstance()->GetResourceManager()->GetArchiveManager()->IsGameVersionValid(GetGameVersion());
#else
#  if defined(NSO_RLGL)
        isGameVersionValid = true;   // the valid-version set is empty in this build, so IsGameVersionValid is always true
#  else
        isGameVersionValid =
            Context::GetRawInstance()->GetResourceManager()->GetArchiveManager()->IsGameVersionValid(GetGameVersion());
#  endif
#endif

        if (!isGameVersionValid) {
            SPDLOG_WARN("Attempting to load Archive \"{}\" with invalid version {}", GetPath(), GetGameVersion());
        }
    }

    auto m = LoadFile("manifest.json");
    if (m != nullptr && m->IsLoaded) {
        try {
            auto json = nlohmann::json::parse(m->Buffer->begin(), m->Buffer->end());
            mManifest.Name = json["name"].get<std::string>();
            mManifest.Icon = json.value("icon", "");
            mManifest.Author = json.value("author", "Unknown");
            mManifest.Version = json.value("version", "1.0");
            mManifest.Website = json.value("website", "https://github.com/Kenix3/libultraship");
            mManifest.Description = json.value("description", "No description provided.");
            mManifest.License = json.value("license", "All rights reserved");
            mManifest.CodeVersion = json.value("code_version", 1);
            mManifest.GameVersion = json.value("game_version", 0xFFFFFFFF);
            mManifest.Main = json.value("main", "");
            mManifest.Binaries = json.value("binaries", std::unordered_map<std::string, std::string>{});
            mManifest.Dependencies = json.value("dependencies", std::vector<std::string>{});
            mManifest.Checksum = json.value("checksum", "");
            mManifest.Signature = json.value("signature", "");
            mManifest.PublicKey = json.value("public_key", "");

            if (mManifest.GameVersion != 0xFFFFFFFF) {
                mHasGameVersion = true;
                SetGameVersion(mManifest.GameVersion);
#if defined(NSO_RLGL_ARCHIVE_VERSIONCHECK)   /* the previous ArchiveManager check; define this to bring it back */
                isGameVersionValid =
                    Context::GetRawInstance()->GetResourceManager()->GetArchiveManager()->IsGameVersionValid(
                        GetGameVersion());
#else
#  if defined(NSO_RLGL)
                isGameVersionValid = true;   // the valid-version set is empty in this build, so IsGameVersionValid is always true
#  else
                isGameVersionValid =
                    Context::GetRawInstance()->GetResourceManager()->GetArchiveManager()->IsGameVersionValid(
                        GetGameVersion());
#  endif
#endif

                if (!isGameVersionValid) {
                    SPDLOG_WARN("Attempting to load Archive \"{}\" with invalid version {}", GetPath(),
                                GetGameVersion());
                }
            }

            Validate();
        } catch (const std::exception& e) {
            SPDLOG_ERROR("Failed to parse metadata.json for archive {}: {}", GetPath(), e.what());
        }
    }

    SetLoaded(opened && (!mHasGameVersion || isGameVersionValid));

    if (!IsLoaded()) {
        Unload();
    }
#endif
}

void Archive::Unload() {
    Close();
    SetLoaded(false);
}

#if !defined(NSO_RLGL)
std::shared_ptr<File> Archive::LoadFile(uint64_t hash) {
    const std::string& filePath =
        *Context::GetRawInstance()->GetResourceManager()->GetArchiveManager()->HashToString(hash);
    return LoadFile(filePath);
}
#endif

std::shared_ptr<std::unordered_map<uint64_t, std::string>> Archive::ListFiles() {
    return mHashes;
}

#if !defined(NSO_RLGL)
std::shared_ptr<std::unordered_map<uint64_t, std::string>> Archive::ListFiles(const std::string& filter) {
    auto result = std::make_shared<std::unordered_map<uint64_t, std::string>>();

    std::copy_if(mHashes->begin(), mHashes->end(), std::inserter(*result, result->begin()),
                 [filter](const std::pair<const int64_t, const std::string&> entry) {
                     return glob_match(filter.c_str(), entry.second.c_str());
                 });

    return result;
}
#endif

bool Archive::HasFile(const std::string& filePath) {
    return HasFile(CRC64(filePath.c_str()));
}

bool Archive::HasFile(uint64_t hash) {
    return mHashes->count(hash) > 0;
}

#if !defined(NSO_RLGL)
bool Archive::HasGameVersion() {
    return mHasGameVersion;
}

uint32_t Archive::GetGameVersion() {
    return mGameVersion;
}

const ArchiveManifest& Archive::GetManifest() {
    return mManifest;
}

bool Archive::IsSigned() {
    return mIsSigned;
}

bool Archive::IsChecksumValid() {
    return mIsChecksumValid;
}
#endif

const std::string& Archive::GetPath() {
    return mPath;
}

bool Archive::IsLoaded() {
    return mIsLoaded;
}

void Archive::SetLoaded(bool isLoaded) {
    mIsLoaded = isLoaded;
}

#if !defined(NSO_RLGL)   /* NSO: only the non-RLGL Archive::Load body called this */
void Archive::SetGameVersion(uint32_t gameVersion) {
    mGameVersion = gameVersion;
}
#endif

void Archive::IndexFile(const std::string& filePath) {
    if (filePath.length() > 5 && filePath.substr(filePath.length() - 5) == ".meta") {
        IndexFile(filePath.substr(0, filePath.length() - 5));
        return;
    }

    (*mHashes)[CRC64(filePath.c_str())] = filePath;
}

void Archive::Validate() {
#if defined(ENABLE_SCRIPTING) && !defined(NSO_RLGL)   /* NSO: the body reads the manifest members, which NSO_RLGL does not store */
    if (mManifest.Checksum.empty()) {
        SPDLOG_WARN("Archive {} does not have a checksum in its metadata, skipping validation", GetPath());
        return;
    }

    auto keystore = Context::GetRawInstance()->GetKeystore();
    auto manager = Context::GetRawInstance()->GetResourceManager()->GetArchiveManager();
    std::vector<uint8_t> manifestKey = StringHelper::HexToBytes(mManifest.PublicKey);

    if (!keystore->HasKey(manifestKey)) {
        auto callback = manager->GetUntrustedArchiveHandler();
        if (callback != nullptr) {
            auto key = KeystoreEntry{ mManifest.Author, manifestKey, KeyOrigin::User };
            bool isTrusted = callback(*this, key);
            if (!isTrusted) {
                SPDLOG_ERROR("Archive {} is untrusted and was rejected by the user.", GetPath());
                return;
            }
            keystore->AddKey(mManifest.Author, manifestKey, key.Origin);
            SPDLOG_INFO("Added new public key for author {} to keystore.", mManifest.Author);
        } else {
            SPDLOG_ERROR("Archive {} is signed by an unknown author, and no handler is available to approve it.",
                         GetPath());
            return;
        }
    }

    std::vector<std::tuple<std::string, std::shared_ptr<File>>> files;

    for (const auto& [hash, filePath] : *mHashes) {
        std::string normalizedPath = filePath;
        std::replace(normalizedPath.begin(), normalizedPath.end(), '\\', '/');

        if (normalizedPath == "manifest.json" || normalizedPath.back() == '/') {
            continue;
        }

        auto file = LoadFile(filePath);
        if (file == nullptr || !file->IsLoaded) {
            SPDLOG_ERROR("Failed to load file {} from archive {} during validation", filePath, GetPath());
            return;
        }

        files.emplace_back(normalizedPath, file);
    }

    std::sort(files.begin(), files.end(),
              [](const std::tuple<std::string, std::shared_ptr<File>>& a,
                 const std::tuple<std::string, std::shared_ptr<File>>& b) { return std::get<0>(a) < std::get<0>(b); });

    crypto_blake2b_ctx ctx;
    crypto_blake2b_init(&ctx, 64);

    for (const auto& [normalizedPath, file] : files) {
        crypto_blake2b_update(&ctx, reinterpret_cast<const uint8_t*>(normalizedPath.c_str()), normalizedPath.length());
        if (file->Buffer->size() > 0) {
            crypto_blake2b_update(&ctx, reinterpret_cast<const uint8_t*>(file->Buffer->data()), file->Buffer->size());
        }
    }

    std::vector<uint8_t> rawHash(64);
    crypto_blake2b_final(&ctx, rawHash.data());
    std::string calculatedChecksumHex = StringHelper::BytesToHex(rawHash);
    if (calculatedChecksumHex != mManifest.Checksum) {
        SPDLOG_ERROR("Checksum validation failed for archive {}. Expected {}, got {}", GetPath(), mManifest.Checksum,
                     calculatedChecksumHex);
        return;
    }

    mIsChecksumValid = true;

    if (mManifest.Signature.empty()) {
        SPDLOG_WARN("Archive {} is marked as signed but does not have a signature in its metadata, skipping signature "
                    "validation",
                    GetPath());
        return;
    }

    std::vector<uint8_t> signature = StringHelper::HexToBytes(mManifest.Signature);

    if (signature.size() != 64) {
        SPDLOG_ERROR("Invalid signature size for archive {}. Expected 64 bytes, got {}", GetPath(), signature.size());
        return;
    }

    bool validSignature = false;

    for (const auto& key : keystore->GetAllKeys()) {
        const int status = crypto_ed25519_check(signature.data(), key.Data.data(), rawHash.data(), rawHash.size());

        if (status == 0) {
            validSignature = true;
            break;
        }
    }

    if (!validSignature) {
        SPDLOG_ERROR(
            "Signature validation failed for archive {}. The archive may have been tampered with or corrupted.",
            GetPath());
        return;
    }

    mIsSigned = true;
    SPDLOG_INFO("Archive {} successfully authenticated.", GetPath());
#endif // ENABLE_SCRIPTING
}

#if defined(NSO_RLGL)   /* NSO: the folder archive's host calls (was in FolderArchive.cpp). No FolderArchive object is built under NSO_RLGL:
                        * a folder mod is a plain Ship::Archive, and Archive::Open/LoadFile below treat a non-O2r archive as a folder. */
#if defined(NSO_RLGL) && !defined(NSO_RLGL_STDFS)
extern "C" {
bool DirectoryExists(const char* dirPath);
struct NsoFilePathList {   // raylib FilePathList, declared here so this file need not include raylib.h
    unsigned int count;
    char** paths;
};
NsoFilePathList LoadDirectoryFilesEx(const char* basePath, const char* filter, bool scanSubdirs);
void UnloadDirectoryFiles(NsoFilePathList files);
}
#endif

/* NSO: folder files are read by the host's raylib (LoadFileData). IsPathFile is a regular file, so a
 * directory stays missing, and an empty file is still a zero-length buffer (LoadFileData returns null
 * when size is 0). */
extern "C" unsigned char* LoadFileData(const char* fileName, int* dataSize);
extern "C" void UnloadFileData(unsigned char* data);
extern "C" bool IsPathFile(const char* path);
#endif
#if defined(NSO_RLGL)   /* NSO: was in O2rArchive.cpp. No O2rArchive object is built under NSO_RLGL: an o2r archive is a plain
                        * Ship::Archive marked with MarkO2r(), and its zip handle is Archive::mNz. */
/* NSO: Archive's own Open/Close/WriteFile/LoadFile under NSO_RLGL. The kind is mIsO2r (MarkO2r, set before Load);
 * otherwise the archive is a folder. Bodies are the old FolderArchive / O2rArchive overrides. */
bool Archive::Open() {
    if (!mIsO2r) {   // a folder: its base path was FolderArchive::mArchiveBasePath = path + "/"
        const std::string folderBase = GetPath() + "/";
#if !defined(NSO_RLGL_STDFS)
        /* NSO: recursive files-only index via host raylib LoadDirectoryFilesEx(..., "FILES*", true).
         * mArchiveBasePath has a trailing slash; passing that in would make entries "base//name". Strip it
         * for the scan so the joined path still has one slash, then Split by mArchiveBasePath as before. */
        std::string base = folderBase;
        while (base.size() > 1 && base.back() == '/') {
            base.pop_back();
        }
        if (DirectoryExists(base.c_str())) {   // missing dir: leave the index empty, no extra warning (old ListFiles was empty if !Exists)
            NsoFilePathList list = LoadDirectoryFilesEx(base.c_str(), "FILES*", true);
            for (unsigned int i = 0; i < list.count; i++) {
                const char* entry = (list.paths != nullptr) ? list.paths[i] : nullptr;
                if (entry == nullptr) {
                    continue;
                }
                auto filePath = StringHelper::Split(std::string(entry), folderBase)[1];
                IndexFile(filePath);
            }
            UnloadDirectoryFiles(list);
        }
        return true;
#else
        auto fileEntries = Directory::ListFiles(folderBase);

        for (auto i = 0; i < fileEntries.size(); i++) {
            auto filePath = StringHelper::Split(fileEntries[i], folderBase)[1];
            IndexFile(filePath);
        }

        return true;
#endif
    }
    if (mIsO2r) {
        mNz = nsozip_open(GetPath().c_str());
        if (mNz == nullptr) {
            SPDLOG_ERROR("Failed to load zip file \"{}\"", GetPath());
            return false;
        }
        const int n = nsozip_count(mNz);
        for (int i = 0; i < n; i++) {
            const char* name = nsozip_name(mNz, i);
            // directory entries are not files of the archive
            if (name[0] == '\0' || name[strlen(name) - 1] == '/') {
                continue;
            }
            IndexFile(name);
        }
        return true;
    }
    return false;
}

bool Archive::Close() {
    if (mIsO2r) {
        nsozip_close(mNz);   // null-safe
        mNz = nullptr;
    }
    return true;   // FolderArchive::Close was return true
}

/* NSO: archives are read only; the only writer (the scene editor via ResourceManager::WriteResource) is not linked */
bool Archive::WriteFile(const std::string& filePath, const std::vector<uint8_t>& data) {
    (void)data;
    if (mIsO2r) {
        SPDLOG_ERROR("NSO: archives are read only (cannot write \"{}\" to {})", filePath, GetPath());
    }
    return false;
}

std::shared_ptr<File> Archive::LoadFile(const std::string& filePath) {
    if (!mIsO2r) {   // a folder; was FolderArchive::LoadFileRaw with mArchiveBasePath = path + "/"
        const std::string path = GetPath() + "/" + filePath;
        if (!IsPathFile(path.c_str())) {   // was FileHelper::Exists: a directory or a missing path is not a regular file
            return nullptr;
        }
        int size = 0;
        unsigned char* data = LoadFileData(path.c_str(), &size);
        auto fileToLoad = std::make_shared<File>();
        if (data == nullptr) {
            /* LoadFileData returns null for both an empty file (size 0, no alloc) and an unreadable
             * regular file (fopen fails). Probe open: an empty file opens, an unreadable one does not,
             * so the latter still comes back as missing, as FileHelper::Exists did. */
            FILE* probe = fopen(path.c_str(), "rb");
            if (probe == nullptr) {
                return nullptr;
            }
            fclose(probe);
            fileToLoad->Buffer = std::make_shared<std::vector<char>>();   // empty regular file
        } else {
            fileToLoad->Buffer = std::make_shared<std::vector<char>>(reinterpret_cast<char*>(data),
                                                                     reinterpret_cast<char*>(data) + size);
            UnloadFileData(data);
        }
        fileToLoad->IsLoaded = true;
        return fileToLoad;
    }
    if (mIsO2r) {
        if (mNz == nullptr) {
            SPDLOG_TRACE("Failed to open file {} from zip archive {}. Archive not open.", filePath, GetPath());
            return nullptr;
        }
        const int idx = nsozip_find(mNz, filePath.c_str());
        if (idx < 0) {
            SPDLOG_TRACE("Failed to find file {} in zip archive  {}.", filePath, GetPath());
            return nullptr;
        }
        const size_t size = nsozip_size(mNz, idx);
        if (size == 0) {   // Filesize 0, no logging needed
            return nullptr;
        }
        auto fileToLoad = std::make_shared<File>();
        fileToLoad->Buffer = std::make_shared<std::vector<char>>(size);
        if (!nsozip_read(mNz, idx, fileToLoad->Buffer->data())) {
            SPDLOG_ERROR("Error reading file {} in zip archive  {}.", filePath, GetPath());
            return nullptr;
        }
        fileToLoad->IsLoaded = true;
        return fileToLoad;
    }
    return nullptr;
}

std::shared_ptr<File> Archive::LoadFile(uint64_t hash) {
    const auto files = ListFiles();   // this archive's map; nullptr if the hash is missing (HashToString could be null)
    if (files == nullptr) {
        return nullptr;
    }
    auto it = files->find(hash);
    if (it == files->end()) {
        return nullptr;
    }
    return LoadFile(it->second);   // the folder raw read or the zip read above
}

/* NSO: was nsozip.c; defined here so nsozip.c is not pulled. C linkage matches nsozip.h. */
/* NSO: own ZIP reader + inflate (see nsozip.h). No libzip, no zlib. */
extern "C" {
#include <stdlib.h>
#include <string.h>

/* raylib's file API (the NSO host exports it; mk64run links raylib): declared here, so raylib.h's types stay
 * out of the game's headers. */
extern unsigned char* LoadFileData(const char* fileName, int* dataSize);
extern void UnloadFileData(unsigned char* data);

typedef struct {
    uint32_t nameOff;   /* into names */
    uint32_t csize, usize, lho;
    uint16_t method;
} NzEntry;

struct NsoZip {
    unsigned char* data;
    size_t size;
    NzEntry* e;
    int count;
    char* names;          /* NUL-terminated names, one after another */
    int* table;           /* open-addressing hash: entry index + 1, 0 = empty */
    uint32_t tableSize;   /* power of two */
};

static uint16_t rd16(const unsigned char* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const unsigned char* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

static uint32_t hashName(const char* s) {   /* FNV-1a */
    uint32_t h = 2166136261u;
    for (; *s; s++) h = (h ^ (unsigned char)*s) * 16777619u;
    return h;
}

void nsozip_close(NsoZip* z) {
    if (!z) return;
    if (z->data) UnloadFileData(z->data);
    free(z->e);
    free(z->names);
    free(z->table);
    free(z);
}

NsoZip* nsozip_open(const char* path) {
    int n = 0;
    unsigned char* d = LoadFileData(path, &n);
    if (!d || n < 22) { if (d) UnloadFileData(d); return NULL; }
    NsoZip* z = (NsoZip*)calloc(1, sizeof(*z));
    if (!z) { UnloadFileData(d); return NULL; }
    z->data = d;
    z->size = (size_t)n;

    /* C++: declare these before any goto fail (C allowed jumping over their initialization). */
    int total = 0;
    uint32_t cdSize = 0, cdOff = 0;
    size_t p = 0, np = 0;

    /* end of central directory: the last 22 bytes + comment */
    long eocd = -1;
    for (long i = (long)n - 22, lim = (long)n - 22 - 65535 < 0 ? 0 : (long)n - 22 - 65535; i >= lim; i--)
        if (rd32(d + i) == 0x06054b50u) { eocd = i; break; }
    if (eocd < 0) goto fail;
    total = rd16(d + eocd + 10);
    cdSize = rd32(d + eocd + 12);
    cdOff = rd32(d + eocd + 16);
    if (total == 0xFFFF || cdSize == 0xFFFFFFFFu || cdOff == 0xFFFFFFFFu) goto fail;   /* ZIP64: not used by .o2r */
    if ((size_t)cdOff + cdSize > z->size) goto fail;

    z->e = (NzEntry*)calloc((size_t)total ? (size_t)total : 1, sizeof(NzEntry));
    z->names = (char*)malloc(cdSize + (size_t)total + 1);   /* names are never longer than the directory */
    if (!z->e || !z->names) goto fail;
    p = cdOff;
    np = 0;
    for (int i = 0; i < total; i++) {
        if (p + 46 > z->size || rd32(d + p) != 0x02014b50u) goto fail;
        const unsigned nl = rd16(d + p + 28), el = rd16(d + p + 30), cl = rd16(d + p + 32);
        if (p + 46 + nl > z->size) goto fail;
        NzEntry* e = &z->e[i];
        e->method = rd16(d + p + 10);
        e->csize = rd32(d + p + 20);
        e->usize = rd32(d + p + 24);
        e->lho = rd32(d + p + 42);
        e->nameOff = (uint32_t)np;
        memcpy(z->names + np, d + p + 46, nl);
        np += nl;
        z->names[np++] = '\0';
        p += 46 + nl + el + cl;
        z->count++;
    }
    z->tableSize = 16;
    while (z->tableSize < (uint32_t)z->count * 2u) z->tableSize <<= 1;
    z->table = (int*)calloc(z->tableSize, sizeof(int));
    if (!z->table) goto fail;
    for (int i = 0; i < z->count; i++) {
        uint32_t h = hashName(z->names + z->e[i].nameOff) & (z->tableSize - 1);
        while (z->table[h]) h = (h + 1) & (z->tableSize - 1);
        z->table[h] = i + 1;
    }
    return z;
fail:
    nsozip_close(z);
    return NULL;
}

int nsozip_count(const NsoZip* z) { return z ? z->count : 0; }

const char* nsozip_name(const NsoZip* z, int i) {
    return (z && i >= 0 && i < z->count) ? z->names + z->e[i].nameOff : NULL;
}

int nsozip_find(const NsoZip* z, const char* name) {
    if (!z || !name || !z->table) return -1;
    uint32_t h = hashName(name) & (z->tableSize - 1);
    while (z->table[h]) {
        const int i = z->table[h] - 1;
        if (strcmp(z->names + z->e[i].nameOff, name) == 0) return i;
        h = (h + 1) & (z->tableSize - 1);
    }
    return -1;
}

size_t nsozip_size(const NsoZip* z, int i) { return (z && i >= 0 && i < z->count) ? z->e[i].usize : 0; }

/* ---- inflate (RFC 1951): canonical Huffman codes decoded by count/symbol tables ---- */
typedef struct { const unsigned char* in; size_t inLen, inPos; uint32_t buf; int cnt; unsigned char* out; size_t outLen, outPos; } Inf;
typedef struct { short count[16]; short symbol[288]; } Huff;

static int getBits(Inf* s, int need) {
    uint32_t v = s->buf;
    while (s->cnt < need) {
        if (s->inPos >= s->inLen) return -1;
        v |= (uint32_t)s->in[s->inPos++] << s->cnt;
        s->cnt += 8;
    }
    s->buf = v >> need;
    s->cnt -= need;
    return (int)(v & ((1u << need) - 1u));
}

static int decode(Inf* s, const Huff* h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= 15; len++) {
        const int b = getBits(s, 1);
        if (b < 0) return -1;
        code |= b;
        const int count = h->count[len];
        if (code - count < first) return h->symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -1;
}

static int construct(Huff* h, const short* length, int n) {   /* < 0 over-subscribed, > 0 incomplete, 0 complete */
    short offs[16];
    for (int l = 0; l <= 15; l++) h->count[l] = 0;
    for (int i = 0; i < n; i++) h->count[length[i]]++;
    if (h->count[0] == n) return 0;
    int left = 1;
    for (int l = 1; l <= 15; l++) {
        left <<= 1;
        left -= h->count[l];
        if (left < 0) return left;
    }
    offs[1] = 0;
    for (int l = 1; l < 15; l++) offs[l + 1] = (short)(offs[l] + h->count[l]);
    for (int i = 0; i < n; i++)
        if (length[i] != 0) h->symbol[offs[length[i]]++] = (short)i;
    return left;
}

static const short kLenBase[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const short kLenExtra[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const short kDistBase[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
static const short kDistExtra[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

static bool codes(Inf* s, const Huff* lc, const Huff* dc) {
    for (;;) {
        int sym = decode(s, lc);
        if (sym < 0) return false;
        if (sym < 256) {
            if (s->outPos >= s->outLen) return false;
            s->out[s->outPos++] = (unsigned char)sym;
        } else if (sym == 256) {
            return true;
        } else {
            sym -= 257;
            if (sym >= 29) return false;
            int e = getBits(s, kLenExtra[sym]);
            if (e < 0) return false;
            const int len = kLenBase[sym] + e;
            sym = decode(s, dc);
            if (sym < 0 || sym >= 30) return false;
            e = getBits(s, kDistExtra[sym]);
            if (e < 0) return false;
            const size_t dist = (size_t)kDistBase[sym] + (size_t)e;
            if (dist > s->outPos || s->outPos + (size_t)len > s->outLen) return false;
            for (int i = 0; i < len; i++, s->outPos++) s->out[s->outPos] = s->out[s->outPos - dist];
        }
    }
}

static bool inflateRaw(const unsigned char* in, size_t inLen, unsigned char* out, size_t outLen) {
    Inf s = { in, inLen, 0, 0, 0, out, outLen, 0 };
    static Huff fixedL, fixedD;   /* built once, then only read */
    static bool fixedReady;       /* (a racy first build writes identical values) */
    int last;
    do {
        last = getBits(&s, 1);
        const int type = getBits(&s, 2);
        if (last < 0 || type < 0) return false;
        if (type == 0) {
            s.buf = 0;
            s.cnt = 0;
            if (s.inPos + 4 > s.inLen) return false;
            const unsigned len = rd16(in + s.inPos), nlen = rd16(in + s.inPos + 2);
            s.inPos += 4;
            if (len != (~nlen & 0xFFFFu) || s.inPos + len > s.inLen || s.outPos + len > s.outLen) return false;
            memcpy(out + s.outPos, in + s.inPos, len);
            s.inPos += len;
            s.outPos += len;
        } else if (type == 1) {
            if (!fixedReady) {
                short l[288];
                int i = 0;
                for (; i < 144; i++) l[i] = 8;
                for (; i < 256; i++) l[i] = 9;
                for (; i < 280; i++) l[i] = 7;
                for (; i < 288; i++) l[i] = 8;
                construct(&fixedL, l, 288);
                for (i = 0; i < 30; i++) l[i] = 5;
                construct(&fixedD, l, 30);
                fixedReady = true;
            }
            if (!codes(&s, &fixedL, &fixedD)) return false;
        } else if (type == 2) {
            static const short order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
            short lengths[320];
            Huff lc, dc;
            const int nlen = getBits(&s, 5) + 257, ndist = getBits(&s, 5) + 1, ncode = getBits(&s, 4) + 4;
            if (nlen < 257 || ndist < 1 || ncode < 4 || nlen > 286 || ndist > 30) return false;
            int i = 0;
            for (; i < ncode; i++) {
                const int b = getBits(&s, 3);
                if (b < 0) return false;
                lengths[order[i]] = (short)b;
            }
            for (; i < 19; i++) lengths[order[i]] = 0;
            if (construct(&lc, lengths, 19) != 0) return false;
            i = 0;
            while (i < nlen + ndist) {
                int sym = decode(&s, &lc);
                if (sym < 0) return false;
                if (sym < 16) {
                    lengths[i++] = (short)sym;
                } else {
                    int len = 0, rep, extra;
                    if (sym == 16) {
                        if (i == 0) return false;
                        len = lengths[i - 1];
                        extra = getBits(&s, 2);
                        rep = 3 + extra;
                    } else if (sym == 17) {
                        extra = getBits(&s, 3);
                        rep = 3 + extra;
                    } else {
                        extra = getBits(&s, 7);
                        rep = 11 + extra;
                    }
                    if (extra < 0 || i + rep > nlen + ndist) return false;
                    while (rep--) lengths[i++] = (short)len;
                }
            }
            if (lengths[256] == 0) return false;
            const int errL = construct(&lc, lengths, nlen);
            if (errL < 0 || (errL > 0 && nlen - lc.count[0] != 1)) return false;
            const int errD = construct(&dc, lengths + nlen, ndist);
            if (errD < 0 || (errD > 0 && ndist - dc.count[0] != 1)) return false;
            if (!codes(&s, &lc, &dc)) return false;
        } else {
            return false;
        }
    } while (!last);
    return s.outPos == outLen;
}

bool nsozip_read(const NsoZip* z, int i, void* out) {
    if (!z || i < 0 || i >= z->count || !out) return false;
    const NzEntry* e = &z->e[i];
    const size_t lho = e->lho;
    if (lho + 30 > z->size || rd32(z->data + lho) != 0x04034b50u) return false;
    const size_t start = lho + 30 + rd16(z->data + lho + 26) + rd16(z->data + lho + 28);
    if (start + e->csize > z->size) return false;
    const unsigned char* src = z->data + start;
    if (e->method == 0) {
        if (e->csize != e->usize) return false;
        memcpy(out, src, e->usize);
        return true;
    }
    if (e->method == 8) return inflateRaw(src, e->csize, (unsigned char*)out, e->usize);
    return false;
}
}
#endif
} // namespace Ship

#include <iostream>
#include <unistd.h>
#include <limits.h>
#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include "ship/config/Config.h"
#include "ship/config/ConsoleVariable.h"
#include "ship/controller/controldeck/ControlDeck.h"
#include "ship/debug/CrashHandler.h"
#include "ship/debug/Console.h"
#include "ship/window/FileDropMgr.h"
#include "ship/events/EventSystem.h"

namespace Ship {
std::unique_ptr<Context> Context::mContext;

Context* Context::GetRawInstance() {
    return mContext.get();
}

#if !defined(NSO_RLGL)
void Context::DestroyInstance() {
    mContext = nullptr;
}
#endif

Context::~Context() {
    SPDLOG_TRACE("destruct context");
#if defined(NSO_RLGL)   /* NSO: no Ship::Window is made (NsoGfxStartup drives Fast3D) */
    if (GetWindow() != nullptr)
#endif
    GetWindow()->SaveWindowToConfig();
    // Explicitly destructing everything so that logging is done last.
#if !defined(NSO_RLGL)
    mAudio = nullptr;
#endif
    mWindow = nullptr;
#if !defined(NSO_RLGL)
    mConsole = nullptr;
    mCrashHandler = nullptr;
    mControlDeck = nullptr;
#endif
#if defined(NSO_RLGL)
    NsoRes::MountedArchives().clear();   // ~ResourceManager no longer runs
#endif
#if !defined(NSO_RLGL)
    mResourceManager = nullptr;
#endif
    mConsoleVariables = nullptr;
#if !defined(NSO_RLGL)
    mEventSystem = nullptr;
#endif
#ifdef ENABLE_SCRIPTING
    if (mScriptLoader) {
        mScriptLoader->UnloadAll();
    }
    mScriptLoader = nullptr;
    mKeystore = nullptr;
#endif
    GetConfig()->Save();
    mConfig = nullptr;
    mLogger->flush();
    mLogger = nullptr;
#ifndef _DEBUG
    mLogThreadPool = nullptr;
#endif
}

#if !defined(NSO_RLGL)
Context* Context::CreateInstance(const std::string& name, const std::string& shortName,
                                 const std::string& configFilePath, const std::vector<std::string>& archivePaths,
                                 const std::unordered_set<uint32_t>& validHashes, uint32_t reservedThreadCount,
                                 AudioSettings audioSettings, std::shared_ptr<Window> window,
                                 std::shared_ptr<ControlDeck> controlDeck) {
    if (mContext == nullptr) {
        mContext = std::make_unique<Context>(name, shortName, configFilePath);
        if (mContext->Init(archivePaths, validHashes, reservedThreadCount, audioSettings, window, controlDeck)) {
            return mContext.get();
        } else {
            SPDLOG_ERROR("Failed to initialize");
            return nullptr;
        };
    }

    SPDLOG_DEBUG("Trying to create a context when it already exists. Returning existing.");

    return GetRawInstance();
}
#endif

Context* Context::CreateUninitializedInstance(const std::string& name, const std::string& shortName,
                                              const std::string& configFilePath) {
    if (mContext == nullptr) {
        mContext = std::make_unique<Context>(name, shortName, configFilePath);
        return mContext.get();
    }

    SPDLOG_DEBUG("Trying to create an uninitialized context when it already exists. Returning existing.");

    return GetRawInstance();
}

Context::Context(std::string name, std::string shortName, std::string configFilePath)
    : mConfigFilePath(std::move(configFilePath)), mName(std::move(name))
#if !defined(NSO_RLGL)
      ,
      mShortName(std::move(shortName))
#endif
{
}

#if defined(NSO_RLGL)
bool Context::Init(const std::vector<std::string>& archivePaths, std::shared_ptr<Window> window) {
    return InitLogging() && InitConfiguration() && InitConsoleVariables() &&
           InitResourceManager(archivePaths) && InitWindow(window);
}
#else
bool Context::Init(const std::vector<std::string>& archivePaths, const std::unordered_set<uint32_t>& validHashes,
                   uint32_t reservedThreadCount, AudioSettings audioSettings, std::shared_ptr<Window> window,
                   std::shared_ptr<ControlDeck> controlDeck) {
    return InitLogging() && InitConfiguration() && InitConsoleVariables() &&
           InitResourceManager(archivePaths, validHashes, reservedThreadCount) &&
           InitControlDeck(controlDeck) &&
           InitCrashHandler() && InitConsole() && InitWindow(window) && InitAudio(audioSettings) &&
#ifdef ENABLE_SCRIPTING
           InitEventSystem() && InitFileDropMgr() && InitScriptLoader();
#else
           InitEventSystem() && InitFileDropMgr();
#endif
}
#endif

bool Context::InitLogging(spdlog::level::level_enum debugBuildLogLevel,
                          spdlog::level::level_enum releaseBuildLogLevel) {
    if (GetLogger() != nullptr) {
        return true;
    }

    try {
        // Setup Logging
#if !defined(NSO_RLGL)   /* NSO: spdlog's global pool feeds only create_async loggers, and nothing makes one; the async
                          * logger below has its own mLogThreadPool. Its idle worker thread is not started. */
        spdlog::init_thread_pool(8192, 1);
#endif
        std::vector<spdlog::sink_ptr> sinks;

#if (!defined(_WIN32)) || defined(_DEBUG)
#if defined(_DEBUG) && defined(_WIN32)
        // LLVM on Windows allocs a hidden console in its entrypoint function.
        // We free that console here to create our own.
        FreeConsole();
        if (AllocConsole() == 0) {
            throw std::system_error(GetLastError(), std::generic_category(), "Failed to create debug console");
        }

        SetConsoleOutputCP(CP_UTF8);

        FILE* fDummy;
        freopen_s(&fDummy, "CONOUT$", "w", stdout);
        freopen_s(&fDummy, "CONOUT$", "w", stderr);
        freopen_s(&fDummy, "CONIN$", "r", stdin);
        std::cout.clear();
        std::clog.clear();
        std::cerr.clear();
        std::cin.clear();

        HANDLE hConOut = CreateFile(_T("CONOUT$"), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                    NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        HANDLE hConIn = CreateFile(_T("CONIN$"), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                                   OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        SetStdHandle(STD_OUTPUT_HANDLE, hConOut);
        SetStdHandle(STD_ERROR_HANDLE, hConOut);
        SetStdHandle(STD_INPUT_HANDLE, hConIn);
        std::wcout.clear();
        std::wclog.clear();
        std::wcerr.clear();
        std::wcin.clear();
#endif
        auto systemConsoleSink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
        systemConsoleSink->set_level(spdlog::level::trace);
        sinks.push_back(systemConsoleSink);
#endif

        auto logPath = GetPathRelativeToAppDirectory(("logs/" + GetName() + ".log"));
        auto fileSink = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(logPath, 1024 * 1024 * 10, 10);
        sinks.push_back(fileSink);
#ifdef _DEBUG
        mLogger = std::make_shared<spdlog::logger>("multi_sink", sinks.begin(), sinks.end());
        GetLogger()->set_level(debugBuildLogLevel);
        GetLogger()->flush_on(spdlog::level::trace);
#else
        mLogThreadPool = std::make_shared<spdlog::details::thread_pool>(8192, 1);
        mLogger = std::make_shared<spdlog::async_logger>(GetName(), sinks.begin(), sinks.end(), mLogThreadPool,
                                                         spdlog::async_overflow_policy::block);
        GetLogger()->set_level(releaseBuildLogLevel);
        GetLogger()->flush_on(spdlog::level::info);
#endif
        GetLogger()->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%@] [%l] %v");

        spdlog::register_logger(GetLogger());
        spdlog::set_default_logger(GetLogger());
        return true;
    } catch (const spdlog::spdlog_ex& ex) {
        std::cout << "Log initialization failed: " << ex.what() << std::endl;
        return false;
    }
}

bool Context::InitConfiguration() {
    if (GetConfig() != nullptr) {
        return true;
    }

    mConfig = std::make_shared<Config>(GetPathRelativeToAppDirectory(mConfigFilePath));

    if (GetConfig() == nullptr) {
        SPDLOG_ERROR("Failed to initialize config");
        return false;
    }

    return true;
}

bool Context::InitConsoleVariables() {
    if (GetConsoleVariables() != nullptr) {
        return true;
    }

    mConsoleVariables = std::make_shared<ConsoleVariable>();

    if (GetConsoleVariables() == nullptr) {
        SPDLOG_ERROR("Failed to initialize console variables");
        return false;
    }

    return true;
}

#if defined(NSO_RLGL)
bool Context::InitResourceManager(const std::vector<std::string>& archivePaths) {
#ifdef ENABLE_SCRIPTING
    InitKeystore();
#endif

    std::string mainPath = GetConfig()->GetString("Game.Main Archive", GetAppDirectoryPath());
    std::string patchesPath = GetConfig()->GetString("Game.Patches Archive", GetAppDirectoryPath() + "/mods");
    NsoRes::RegisterImporter(NsoRes::Importer(NsoRes::ReadJson), RESOURCE_FORMAT_BINARY, "Json",
                             static_cast<uint32_t>(ResourceType::Json), 0);
    NsoRes::RegisterImporter(NsoRes::Importer(NsoRes::ReadShader), RESOURCE_FORMAT_BINARY, "Shader",
                             static_cast<uint32_t>(ResourceType::Shader), 0);
    if (archivePaths.empty()) {
        NsoRes::MountArchives(std::vector<std::string>{ mainPath, patchesPath });
    } else {
        NsoRes::MountArchives(archivePaths);
    }

    if (NsoRes::MountedArchives().empty()) {   // IsLoaded is !MountedArchives().empty()
        SPDLOG_ERROR("Main OTR file not found!");
#ifdef __IOS__
        // We need this exit to close the app when we dismiss the dialog
        exit(0);
#endif
        return false;
    }

    return true;
}
#else
bool Context::InitResourceManager(const std::vector<std::string>& archivePaths,
                                  const std::unordered_set<uint32_t>& validHashes, uint32_t reservedThreadCount,
                                  const bool allowEmptyPaths) {
    if (GetResourceManager() != nullptr) {
        return true;
    }

#ifdef ENABLE_SCRIPTING
    InitKeystore();
#endif

    mMainPath = GetConfig()->GetString("Game.Main Archive", GetAppDirectoryPath());
    mPatchesPath = GetConfig()->GetString("Game.Patches Archive", GetAppDirectoryPath() + "/mods");
    if (archivePaths.empty()) {
        std::vector<std::string> paths = std::vector<std::string>();
        paths.push_back(mMainPath);
        paths.push_back(mPatchesPath);

        mResourceManager = std::make_unique<ResourceManager>();
        GetResourceManager()->Init(paths, validHashes, reservedThreadCount);
    } else {
        mResourceManager = std::make_unique<ResourceManager>();
        GetResourceManager()->Init(archivePaths, validHashes, reservedThreadCount);
    }

    if (!allowEmptyPaths && !GetResourceManager()->IsLoaded()) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "OTR file not found",
                                 "Main OTR file not found. Please generate one", nullptr);
        SPDLOG_ERROR("Main OTR file not found!");
#ifdef __IOS__
        // We need this exit to close the app when we dismiss the dialog
        exit(0);
#endif
        return false;
    }

    return true;
}
#endif

#if !defined(NSO_RLGL)
bool Context::InitControlDeck(std::shared_ptr<ControlDeck> controlDeck) {
    if (GetControlDeck() != nullptr) {
        return true;
    }

    mControlDeck = controlDeck;

#if !defined(NSO_RLGL)   /* NSO: Engine builds no ControlDeck under NSO_RLGL; a null deck is success */
    if (GetControlDeck() == nullptr) {
        SPDLOG_ERROR("Failed to initialize control deck");
        return false;
    }
#endif

    // Bring up the SDL game-controller subsystem here rather than in osContInit, so controllers work
    // in pre-game UI (e.g. navigating extraction prompts). osContInit still runs ControlDeck::Init(),
    // which needs the game's controllerBits.
#if !defined(NSO_RLGL)   /* NSO: pads come from the NSO hook, not SDL game controllers */
    std::string controllerDb = LocateFileAcrossAppDirs("gamecontrollerdb.txt");
    int mappingsAdded = SDL_GameControllerAddMappingsFromFile(controllerDb.c_str());
    if (mappingsAdded >= 0) {
        SPDLOG_INFO("Added SDL game controller mappings from \"{}\" ({})", controllerDb, mappingsAdded);
    } else {
        SPDLOG_WARN("Failed to add SDL game controller mappings from \"{}\" ({})", controllerDb, SDL_GetError());
    }
    SDL_SetHint(SDL_HINT_JOYSTICK_THREAD, "1");
    if (SDL_Init(SDL_INIT_GAMECONTROLLER) != 0) {
        SPDLOG_WARN("Failed to initialize SDL game controllers ({})", SDL_GetError());
    }
#endif

    return true;
}
#endif

#if !defined(NSO_RLGL)
bool Context::InitCrashHandler() {
    if (GetCrashHandler() != nullptr) {
        return true;
    }

    mCrashHandler = std::make_shared<CrashHandler>();

    if (GetCrashHandler() == nullptr) {
        SPDLOG_ERROR("Failed to initialize crash handler");
        return false;
    }

    return true;
}

bool Context::InitAudio(AudioSettings settings) {
    if (GetAudio() != nullptr) {
        return true;
    }

    mAudio = std::make_shared<Audio>(settings);

    if (GetAudio() == nullptr) {
        SPDLOG_ERROR("Failed to initialize audio");
        return false;
    }

    GetAudio()->Init();
    return true;
}

bool Context::InitConsole() {
    if (GetConsole() != nullptr) {
        return true;
    }

    mConsole = std::make_shared<Console>();

    if (GetConsole() == nullptr) {
        SPDLOG_ERROR("Failed to initialize console");
        return false;
    }

    GetConsole()->Init();

    return true;
}
#endif

bool Context::InitWindow(std::shared_ptr<Window> window) {
    if (GetWindow() != nullptr) {
        return true;
    }

    mWindow = window;

    if (GetWindow() == nullptr) {
        SPDLOG_ERROR("Failed to initialize window");
        return false;
    }

    GetWindow()->Init();

    return true;
}

#if !defined(NSO_RLGL)
bool Context::InitFileDropMgr() {
    if (GetFileDropMgr() != nullptr) {
        return true;
    }

    mFileDropMgr = std::make_shared<FileDropMgr>();
    if (GetFileDropMgr() == nullptr) {
        SPDLOG_ERROR("Failed to initialize file drop manager");
        return false;
    }
    return true;
}

bool Context::InitEventSystem() {
    if (GetEventSystem() != nullptr) {
        return true;
    }

    mEventSystem = std::make_shared<EventSystem>();
    if (GetEventSystem() == nullptr) {
        SPDLOG_ERROR("Failed to initialize event system");
        return false;
    }
    return true;
}
#endif

#ifdef ENABLE_SCRIPTING
bool Context::InitScriptLoader(std::unordered_map<std::string, std::string> compileDefines, int codeVersion,
                               std::string buildOptions, std::vector<std::string> includePaths,
                               std::vector<std::string> libraryPaths, std::vector<std::string> libraries) {
    if (GetScriptLoader() != nullptr) {
        return true;
    }

    mScriptLoader = std::make_shared<ScriptLoader>(compileDefines, codeVersion, buildOptions, includePaths,
                                                   libraryPaths, libraries);
    if (GetScriptLoader() == nullptr) {
        SPDLOG_ERROR("Failed to initialize script system");
        return false;
    }
    return true;
}

bool Context::InitKeystore() {
    if (GetKeystore() != nullptr) {
        return true;
    }

    mKeystore = std::make_shared<Keystore>();
    if (GetKeystore() == nullptr) {
        SPDLOG_ERROR("Failed to initialize keystore system");
        return false;
    }
    return true;
}
#endif // ENABLE_SCRIPTING

std::shared_ptr<ConsoleVariable> Context::GetConsoleVariables() const {
    return mConsoleVariables;
}

std::shared_ptr<spdlog::logger> Context::GetLogger() const {
    return mLogger;
}

std::shared_ptr<Config> Context::GetConfig() const {
    return mConfig;
}

#if !defined(NSO_RLGL)
std::shared_ptr<ResourceManager> Context::GetResourceManager() const {
    return mResourceManager;
}
#endif

#if !defined(NSO_RLGL)
std::shared_ptr<ControlDeck> Context::GetControlDeck() const {
    return mControlDeck;
}
#endif

#if !defined(NSO_RLGL)
std::shared_ptr<CrashHandler> Context::GetCrashHandler() const {
    return mCrashHandler;
}
#endif

std::shared_ptr<Window> Context::GetWindow() const {
    return mWindow;
}

#if !defined(NSO_RLGL)
std::shared_ptr<Console> Context::GetConsole() const {
    return mConsole;
}

std::shared_ptr<Audio> Context::GetAudio() const {
    return mAudio;
}

std::shared_ptr<FileDropMgr> Context::GetFileDropMgr() const {
    return mFileDropMgr;
}

std::shared_ptr<EventSystem> Context::GetEventSystem() const {
    return mEventSystem;
}
#endif

#ifdef ENABLE_SCRIPTING
std::shared_ptr<ScriptLoader> Context::GetScriptLoader() const {
    return mScriptLoader;
}

std::shared_ptr<Keystore> Context::GetKeystore() const {
    return mKeystore;
}
#endif

std::string Context::GetName() const {
    return mName;
}

#if !defined(NSO_RLGL)
std::string Context::GetShortName() const {
    return mShortName;
}
#endif

std::string Context::GetAppBundlePath() {
#if defined(__linux__)
    /* NSO in-process module: bundled port assets live beside the module. */
    if (std::getenv("NSO_EMBED_MODE") != nullptr) {
        const char* embedPath = std::getenv("SHIP_APP_DIR");
        if (embedPath != nullptr && embedPath[0] != '\0') {
            return std::string(embedPath);
        }
    }
#endif
#if defined(__ANDROID__)
    const char* externaldir = SDL_AndroidGetExternalStoragePath();
    if (externaldir != NULL) {
        return externaldir;
    }
#endif

#ifdef __IOS__
    const char* home = getenv("HOME");
    return std::string(home) + "/Documents";
#endif

#ifdef NON_PORTABLE
    return CMAKE_INSTALL_PREFIX;
#else
#ifdef __APPLE__
    FolderManager folderManager;
    return folderManager.getMainBundlePath();
#endif

#ifdef __linux__
    std::string progpath(PATH_MAX, '\0');
    int len = readlink("/proc/self/exe", &progpath[0], progpath.size() - 1);
    if (len != -1) {
        progpath.resize(len);

        // Find the last '/' and remove everything after it
        long unsigned int lastSlash = progpath.find_last_of("/");
        if (lastSlash != std::string::npos) {
            progpath.erase(lastSlash);
        }

        return progpath;
    }
#endif

#ifdef _WIN32
    std::wstring progpath(MAX_PATH, '\0');

    int len = GetModuleFileNameW(NULL, &progpath[0], progpath.size());
    if (len != 0 && len < progpath.size()) {
        progpath.resize(len);

        // Find the last '\' and remove everything after it
        long unsigned int lastSlash = progpath.find_last_of('\\');
        if (lastSlash != std::string::npos) {
            progpath.erase(lastSlash);
        }

        // Convert wstring to string
        len = WideCharToMultiByte(CP_UTF8, 0, progpath.data(), (int)progpath.size(), nullptr, 0, nullptr, nullptr);
        std::string newProgpath(len, 0);
        WideCharToMultiByte(CP_UTF8, 0, progpath.data(), (int)progpath.size(), &newProgpath[0], len, nullptr, nullptr);

        return newProgpath;
    }
#endif

    return ".";
#endif
}

std::string Context::GetAppDirectoryPath(const std::string& appName) {
#if defined(__ANDROID__)
    const char* externaldir = SDL_AndroidGetExternalStoragePath();
    if (externaldir != NULL) {
        return externaldir;
    }
#endif

#ifdef __IOS__
    const char* home = getenv("HOME");
    return std::string(home) + "/Documents";
#endif

#if defined(__APPLE__)
    FolderManager foldermanager;
    if (char* fpath = std::getenv("SHIP_HOME")) {
        const char* appBundleID = strrchr(fpath, '/');
        if (appBundleID != nullptr) {
            foldermanager.CreateAppSupportDirectory(appBundleID + 1);
        }
        if (fpath[0] == '~') {
            const char* home = getenv("HOME") ? getenv("HOME") : getpwuid(getuid())->pw_dir;
            return std::string(home) + std::string(fpath).substr(1);
        }
        return std::string(fpath);
    }
#endif

#if defined(__linux__)
    char* fpath = std::getenv("SHIP_HOME");
    if (fpath != NULL) {
        return std::string(fpath);
    }
#endif

#ifdef NON_PORTABLE
    const std::string& effectiveAppName = appName.empty() ? GetRawInstance()->mShortName : appName;
    char* prefpath = SDL_GetPrefPath(NULL, effectiveAppName.c_str());
    if (prefpath != NULL) {
        std::string ret(prefpath);
        SDL_free(prefpath);
        return ret;
    }
#endif

    return ".";
}

std::string Context::GetPathRelativeToAppBundle(const std::string& path) {
    return GetAppBundlePath() + "/" + path;
}

std::string Context::GetPathRelativeToAppDirectory(const std::string& path, const std::string& appName) {
    return GetAppDirectoryPath(appName) + "/" + path;
}

#if defined(NSO_RLGL)   /* NSO: the host's raylib FileExists (access F_OK: files and directories, like std::filesystem::exists) */
extern "C" bool FileExists(const char* fileName);
std::string Context::LocateFileAcrossAppDirs(const std::string& path, const std::string& appName) {
    std::string fpath;

    // app configuration dir
    fpath = GetPathRelativeToAppDirectory(path, appName);
    if (FileExists(fpath.c_str())) {
        return fpath;
    }
    // app install dir
    fpath = GetPathRelativeToAppBundle(path);
    if (FileExists(fpath.c_str())) {
        return fpath;
    }
    // current dir
    return "./" + std::string(path);
}
#else
std::string Context::LocateFileAcrossAppDirs(const std::string& path, const std::string& appName) {
    std::string fpath;

    // app configuration dir
    fpath = GetPathRelativeToAppDirectory(path, appName);
    if (std::filesystem::exists(fpath)) {
        return fpath;
    }
    // app install dir
    fpath = GetPathRelativeToAppBundle(path);
    if (std::filesystem::exists(fpath)) {
        return fpath;
    }
    // current dir
    return "./" + std::string(path);
}
#endif

} // namespace Ship

#if defined(NSO_RLGL)   /* NSO: was in os.cpp; defining them here so os.cpp.o is not pulled */
#include "libultraship/libultraship.h"

#if defined(__linux__)
/* NSO in-process module hook (defined by the embedding module). */
extern "C" bool NsoLusWriteControllerInput(OSContPad* pad) __attribute__((weak));
extern "C" uint8_t NsoLusControllerBits(void) __attribute__((weak));   /* the module's plugged-in pads */
#endif

// Establish a chrono duration for the N64 46.875MHz clock rate
typedef std::ratio<3000, 64> n64ClockRatio;
typedef std::ratio_divide<std::micro, n64ClockRatio> n64CycleRate;
typedef std::chrono::duration<long long, n64CycleRate> n64CycleRateDuration;

extern "C" {
uint8_t __osMaxControllers = MAXCONTROLLERS;
uint64_t __osCurrentTime = 0;

int32_t osContInit(OSMesgQueue* mq, uint8_t* controllerBits, OSContStatus* status) {
    *controllerBits = 0;
    status->status |= 1;

    // The SDL game-controller subsystem and mappings are brought up earlier, in Context::InitControlDeck,
    // so controllers work in pre-game UI. ControlDeck::Init stays here as it needs the game's controllerBits.
#if defined(NSO_RLGL)
    *controllerBits |= 1 << 0;   // what ControlDeck::Init did; nothing else read mControllerBits
#else
    Ship::Context::GetRawInstance()->GetControlDeck()->Init(controllerBits);
#endif
#if defined(__linux__)
    if (NsoLusControllerBits != nullptr) *controllerBits = NsoLusControllerBits();   /* NSO gives players 1-4 */
#endif

    return 0;
}

int32_t osContStartReadData(OSMesgQueue* mesg) {
    return 0;
}

void osContGetReadData(OSContPad* pad) {
    memset(pad, 0, sizeof(OSContPad) * __osMaxControllers);

#if defined(__linux__)
    if (NsoLusWriteControllerInput != nullptr && NsoLusWriteControllerInput(pad)) {
        return;
    }
#endif

#if !defined(NSO_RLGL)
    Ship::Context::GetRawInstance()->GetControlDeck()->WriteToPad(pad);
#endif
}

void osSetTime(OSTime time) {
    __osCurrentTime =
        std::chrono::duration_cast<n64CycleRateDuration>(std::chrono::steady_clock::now().time_since_epoch()).count() +
        time;
}

// Returns the OS time matching the N64 46.875MHz cycle rate
uint64_t osGetTime() {
    return std::chrono::duration_cast<n64CycleRateDuration>(std::chrono::steady_clock::now().time_since_epoch())
               .count() -
           __osCurrentTime;
}

// Returns the CPU clock count matching the N64 46.875Mhz cycle rate
uint32_t osGetCount() {
    return std::chrono::duration_cast<n64CycleRateDuration>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

OSPiHandle* osCartRomInit() {
    return NULL;
}

int osSetTimer(OSTimer* t, OSTime countdown, OSTime interval, OSMesgQueue* mq, OSMesg msg) {
    return 0;
}

int32_t osEPiStartDma(OSPiHandle* pihandle, OSIoMesg* mb, int32_t direction) {
    return 0;
}

uint32_t osAiGetLength() {
    // TODO: Implement
    return 0;
}

int32_t osAiSetNextBuffer(void* buff, size_t len) {
    // TODO: Implement
    return 0;
}

#if defined(NSO_RLGL)   /* NSO: pads come from the NSO hook; no LUS controller/mapping stack */
int32_t __osMotorAccess(OSPfs* pfs, uint32_t vibrate) { return 0; }
#else
int32_t __osMotorAccess(OSPfs* pfs, uint32_t vibrate) {
    auto io = Ship::Context::GetRawInstance()->GetControlDeck()->GetControllerByPort(pfs->channel)->GetRumble();
    if (vibrate) {
        io->StartRumble();
    } else {
        io->StopRumble();
    }

    return 0;
}
#endif

int32_t osMotorInit(OSMesgQueue* ctrlrqueue, OSPfs* pfs, int32_t channel) {
    pfs->channel = channel;
    return 0;
}
}

#if defined(NSO_RLGL)   /* NSO: the libultra shims from os_cache, os_mesg, os_pi, os_eeprom and os_vi; defined here so those objects are not pulled */
#include <atomic>
#include <chrono>
#include <thread>
#if defined(NSO_RLGL)   /* NSO: default.sav is read and written by the host's raylib (LoadFileData / SaveFileData) */
extern "C" unsigned char* LoadFileData(const char* fileName, int* dataSize);
extern "C" void UnloadFileData(unsigned char* data);
extern "C" bool SaveFileData(const char* fileName, void* data, int dataSize);
#endif

extern "C" {

void osWritebackDCacheAll() {
}

void osInvalICache(void* p, int32_t x) {
}

void osWritebackDCache(void* p, int32_t x) {
}

void osInvalDCache(void* p, int32_t l) {
}

__OSEventState __osEventStateTab[OS_NUM_EVENTS] = { 0 };

void osCreateMesgQueue(OSMesgQueue* mq, OSMesg* msgBuf, int32_t count) {
    mq->validCount = 0;
    mq->first = 0;
    mq->msgCount = count;
    mq->msg = msgBuf;
    return;
}

int32_t osSendMesg(OSMesgQueue* mq, OSMesg msg, int32_t flag) {
    int32_t index;
    if (mq->validCount >= mq->msgCount) {
        return -1;
    }
    index = (mq->first + mq->validCount) % mq->msgCount;
    mq->msg[index] = msg;
    mq->validCount++;

    return 0;
}

int32_t osJamMesg(OSMesgQueue* mq, OSMesg msg, int32_t flag) {
    if (mq->validCount == 0) {
        return -1;
    }

    mq->first = (mq->first + mq->msgCount - 1) % mq->msgCount;
    mq->msg[mq->first] = msg;
    mq->validCount++;

    return 0;
}

int32_t osRecvMesg(OSMesgQueue* mq, OSMesg* msg, int32_t flag) {
    if (mq->validCount == 0) {
        return -1;
    }
    if (msg != NULL) {
        *msg = *(mq->first + mq->msg);
    }
    mq->first = (mq->first + 1) % mq->msgCount;
    mq->validCount--;

    return 0;
}

void osSetEventMesg(OSEvent event, OSMesgQueue* mq, OSMesg msg) {

    __OSEventState* es = &__osEventStateTab[event];

    es->queue = mq;
    es->msg = msg;
}

void osCreatePiManager(OSPri pri, OSMesgQueue* cmdQ, OSMesg* cmdBuf, int32_t cmdMsgCnt) {
}

int32_t osPiReadIo(uint32_t a, uint32_t* b) {
    return 0;
}

int32_t osPiWriteIo(uint32_t devAddr, uint32_t data) {
    return 0;
}

int32_t osPiStartDma(OSIoMesg* mb, int32_t priority, int32_t direction, uintptr_t devAddr, void* vAddr, size_t nbytes,
                     OSMesgQueue* mq) {
    // On N64, DMA reads from ROM which has no bounds — the last chunk of
    // an audio sample can extend past the data. On PC, clamp to the blob size
    // and zero-fill the remainder so ADPCM decoding sees silence.
#if defined(NSO_RLGL)   /* NSO: no AudioDma registry is registered, so Clamp would return nbytes unchanged */
    size_t safeBytes = nbytes;
#else
    size_t safeBytes = AudioDma_Clamp(devAddr, nbytes);
#endif
    if (safeBytes < nbytes) {
        memset(vAddr, 0, nbytes);
    }
    memcpy(vAddr, (const void*)devAddr, safeBytes);
    return 0;
}

int32_t osEepromProbe(OSMesgQueue* mq) {
    return EEPROM_TYPE_4K;
}

int32_t osEepromLongRead(OSMesgQueue* mq, uint8_t address, uint8_t* buffer, int32_t length) {
    u8 content[512];
    s32 ret = -1;

#if defined(NSO_RLGL)
    const std::string save_file = Ship::Context::GetPathRelativeToAppDirectory("default.sav");
    int size = 0;
    unsigned char* data = LoadFileData(save_file.c_str(), &size);
    if (data == NULL) {
        return -1;
    }
    if (size >= 512) {   // fread(content, 1, 512) succeeded: the first 512 bytes, as before
        memcpy(content, data, 512);
        memcpy(buffer, content + address * 8, length);
        ret = 0;
    }
    UnloadFileData(data);
#else
    const std::string save_file = Ship::Context::GetPathRelativeToAppDirectory("default.sav");
    FILE* fp = fopen(save_file.c_str(), "rb");
    if (fp == NULL) {
        return -1;
    }
    if (fread(content, 1, 512, fp) == 512) {
        memcpy(buffer, content + address * 8, length);
        ret = 0;
    }
    fclose(fp);

#endif
    return ret;
}

int32_t osEepromRead(OSMesgQueue* mq, u8 address, u8* buffer) {
    return osEepromLongRead(mq, address, buffer, 8);
}

int32_t osEepromLongWrite(OSMesgQueue* mq, uint8_t address, uint8_t* buffer, int32_t length) {
    u8 content[512] = { 0 };
    if (address != 0 || length != 512) {
        osEepromLongRead(mq, 0, content, 512);
    }
    memcpy(content + address * 8, buffer, length);

#if defined(NSO_RLGL)
    const std::string save_file = Ship::Context::GetPathRelativeToAppDirectory("default.sav");
    return SaveFileData(save_file.c_str(), content, 512) ? 0 : -1;
#else
    const std::string save_file = Ship::Context::GetPathRelativeToAppDirectory("default.sav");
    FILE* fp = fopen(save_file.c_str(), "wb");
    if (fp == NULL) {
        return -1;
    }
    s32 ret = fwrite(content, 1, 512, fp) == 512 ? 0 : -1;
    fclose(fp);
    return ret;
#endif
}

int32_t osEepromWrite(OSMesgQueue* mq, uint8_t address, uint8_t* buffer) {
    return osEepromLongWrite(mq, address, buffer, 8);
}

Uint32 __lusViCallback(Uint32 interval, void* param) {
    __OSEventState* es = &__osEventStateTab[OS_EVENT_VI];

    if (es && es->queue) {
        osSendMesg(es->queue, es->msg, OS_MESG_NOBLOCK);
    }

    return interval;
}

void osCreateViManager(OSPri pri) {
#if defined(NSO_RLGL)   /* NSO: one detached 16 ms ticker thread instead of an SDL timer */
    static std::atomic<bool> started{ false };
    if (!started.exchange(true)) {
        std::thread([]() {
            for (;;) {
                std::this_thread::sleep_for(std::chrono::milliseconds(16));
                __lusViCallback(16, nullptr);
            }
        }).detach();
    }
#else
    SDL_AddTimer(16, &__lusViCallback, NULL);
#endif
}

void osViSetEvent(OSMesgQueue* queue, OSMesg mesg, uint32_t c) {

    __OSEventState* es = &__osEventStateTab[OS_EVENT_VI];

    es->queue = queue;
    es->msg = mesg;
}

void osViSwapBuffer(void* a) {
}

void osViSetSpecialFeatures(uint32_t a) {
}

void osViSetMode(OSViMode* a) {
}

void osViBlack(uint8_t a) {
}

void* osViGetNextFramebuffer() {
    return nullptr;
}

void* osViGetCurrentFramebuffer() {
    return nullptr;
}

void osViSetXScale(float a) {
}

void osViSetYScale(float a) {
}

}
#endif
#endif

#if defined(NSO_RLGL)   /* NSO: was in ControlDeck.cpp; defining them here so ControlDeck.cpp.o is not pulled */
#include "libultraship/controller/controldeck/ControlDeck.h"

namespace Ship {

#if !defined(NSO_RLGL)   /* NSO: Engine builds no ControlDeck under NSO_RLGL */
ControlDeck::ControlDeck(std::vector<CONTROLLERBUTTONS_T> additionalBitmasks,
                         std::shared_ptr<ControllerDefaultMappings> controllerDefaultMappings,
                         std::unordered_map<CONTROLLERBUTTONS_T, std::string> buttonNames) {
#if !defined(NSO_RLGL)   /* NSO: no device manager, SDL device settings or default mappings in the module */
    mConnectedPhysicalDeviceManager = std::make_shared<ConnectedPhysicalDeviceManager>();
    mGlobalSDLDeviceSettings = std::make_shared<GlobalSDLDeviceSettings>();
    mControllerDefaultMappings = controllerDefaultMappings == nullptr ? std::make_shared<ControllerDefaultMappings>()
                                                                      : controllerDefaultMappings;
#endif
}
#endif

#if !defined(NSO_RLGL)
ControlDeck::~ControlDeck() {
    SPDLOG_TRACE("destruct control deck");
}
#endif

#if !defined(NSO_RLGL)
void ControlDeck::Init(uint8_t* controllerBits) {
    mControllerBits = controllerBits;
    *mControllerBits |= 1 << 0;

    for (auto port : mPorts) {
        if (port->GetConnectedController()->HasConfig()) {
            port->GetConnectedController()->ReloadAllMappingsFromConfig();
        }
    }

    // if we don't have a config for controller 1, set default bindings
    if (!mPorts[0]->GetConnectedController()->HasConfig()) {
        mPorts[0]->GetConnectedController()->AddDefaultMappings(PhysicalDeviceType::Keyboard);
        mPorts[0]->GetConnectedController()->AddDefaultMappings(PhysicalDeviceType::Mouse);
        mPorts[0]->GetConnectedController()->AddDefaultMappings(PhysicalDeviceType::SDLGamepad);
    }
}
#endif

#if !defined(NSO_RLGL)
bool ControlDeck::ProcessKeyboardEvent(KbEventType eventType, KbScancode scancode) {
    bool result = false;
    for (auto port : mPorts) {
        auto controller = port->GetConnectedController();

        if (controller != nullptr) {
            result = controller->ProcessKeyboardEvent(eventType, scancode) || result;
        }
    }

    return result;
}
#endif

#if !defined(NSO_RLGL)
bool ControlDeck::ProcessMouseButtonEvent(bool isPressed, MouseBtn button) {
    bool result = false;
    for (auto port : mPorts) {
        auto controller = port->GetConnectedController();

        if (controller != nullptr) {
            result = controller->ProcessMouseButtonEvent(isPressed, button) || result;
        }
    }

    return result;
}
#endif

#if !defined(NSO_RLGL)
bool ControlDeck::AllGameInputBlocked() {
    return !mGameInputBlockers.empty();
}
#endif

#if !defined(NSO_RLGL)
bool ControlDeck::GamepadGameInputBlocked() {
    // block controller input when using the controller to navigate imgui menus
    return AllGameInputBlocked() ||
           Context::GetRawInstance()->GetWindow()->GetGui()->GetMenuOrMenubarVisible() &&
               Ship::Context::GetRawInstance()->GetConsoleVariables()->GetInteger(CVAR_IMGUI_CONTROLLER_NAV, 0);
}
#endif

#if !defined(NSO_RLGL)
bool ControlDeck::KeyboardGameInputBlocked() {
    // block keyboard input when typing in imgui
    ImGuiWindow* activeIDWindow = ImGui::GetCurrentContext()->ActiveIdWindow;
    return AllGameInputBlocked() ||
           (activeIDWindow != NULL &&
            activeIDWindow->ID != Context::GetRawInstance()->GetWindow()->GetGui()->GetMainGameWindowID()) ||
           ImGui::GetTopMostPopupModal() != NULL; // ImGui::GetIO().WantCaptureKeyboard, but ActiveId check altered
}
#endif

#if !defined(NSO_RLGL)
bool ControlDeck::MouseGameInputBlocked() {
    // block mouse input when user interacting with gui
    ImGuiWindow* window = ImGui::GetCurrentContext()->HoveredWindow;
    if (window == NULL) {
        return true;
    }
    return AllGameInputBlocked() ||
           (window->ID != Context::GetRawInstance()->GetWindow()->GetGui()->GetMainGameWindowID());
}
#endif

#if !defined(NSO_RLGL)
std::shared_ptr<Controller> ControlDeck::GetControllerByPort(uint8_t port) {
    return mPorts[port]->GetConnectedController();
}
#endif

#if !defined(NSO_RLGL)
void ControlDeck::BlockGameInput(int32_t blockId) {
    mGameInputBlockers[blockId] = true;
}
#endif

#if !defined(NSO_RLGL)
void ControlDeck::UnblockGameInput(int32_t blockId) {
    mGameInputBlockers.erase(blockId);
}
#endif

#if !defined(NSO_RLGL)
std::shared_ptr<ConnectedPhysicalDeviceManager> ControlDeck::GetConnectedPhysicalDeviceManager() {
    return mConnectedPhysicalDeviceManager;
}
#endif

#if !defined(NSO_RLGL)
std::shared_ptr<GlobalSDLDeviceSettings> ControlDeck::GetGlobalSDLDeviceSettings() {
    return mGlobalSDLDeviceSettings;
}
#endif

#if !defined(NSO_RLGL)
std::shared_ptr<ControllerDefaultMappings> ControlDeck::GetControllerDefaultMappings() {
    return mControllerDefaultMappings;
}
#endif

#if !defined(NSO_RLGL)
const std::unordered_map<CONTROLLERBUTTONS_T, std::string>& ControlDeck::GetAllButtonNames() const {
    return mButtonNames;
}
#endif

#if !defined(NSO_RLGL)
std::string ControlDeck::GetButtonNameForBitmask(CONTROLLERBUTTONS_T bitmask) {
    // if we don't have a name for this bitmask,
    // return the stringified bitmask
    if (!mButtonNames.contains(bitmask)) {
        return std::to_string(bitmask);
    }

    return mButtonNames[bitmask];
}
#endif
} // namespace Ship

namespace LUS {
#if !defined(NSO_RLGL)   /* NSO: Engine builds no ControlDeck under NSO_RLGL */
ControlDeck::ControlDeck(std::vector<CONTROLLERBUTTONS_T> additionalBitmasks,
                         std::shared_ptr<Ship::ControllerDefaultMappings> controllerDefaultMappings,
                         std::unordered_map<CONTROLLERBUTTONS_T, std::string> buttonNames)
    : Ship::ControlDeck(additionalBitmasks, controllerDefaultMappings, buttonNames), mPads(nullptr) {
#if !defined(NSO_RLGL)   /* NSO: no per-port Controller objects (button/stick/rumble/LED mappings); the bitmask list is only for them */
    std::vector<CONTROLLERBUTTONS_T> bitmasks;
    for (auto [bitmask, name] : buttonNames) {
        bitmasks.push_back(bitmask);
    }
    bitmasks.insert(bitmasks.end(), additionalBitmasks.begin(), additionalBitmasks.end());
    for (int32_t i = 0; i < MAXCONTROLLERS; i++) {
        mPorts.push_back(std::make_shared<Ship::ControlPort>(i, std::make_shared<Controller>(i, bitmasks)));
    }
#endif
}
#endif

#if !defined(NSO_RLGL)   /* NSO: Engine passes its own mappings and names; these defaults are unused */
ControlDeck::ControlDeck(std::vector<CONTROLLERBUTTONS_T> additionalBitmasks)
    : ControlDeck(additionalBitmasks,
#if defined(NSO_RLGL)
                  std::shared_ptr<Ship::ControllerDefaultMappings>(),
#else
                  std::make_shared<LUS::ControllerDefaultMappings>(),
#endif
                  std::unordered_map<CONTROLLERBUTTONS_T, std::string>({
                      { BTN_A, "A" },
                      { BTN_B, "B" },
                      { BTN_L, "L" },
                      { BTN_R, "R" },
                      { BTN_Z, "Z" },
                      { BTN_START, "Start" },
                      { BTN_CLEFT, "CLeft" },
                      { BTN_CRIGHT, "CRight" },
                      { BTN_CUP, "CUp" },
                      { BTN_CDOWN, "CDown" },
                      { BTN_DLEFT, "DLeft" },
                      { BTN_DRIGHT, "DRight" },
                      { BTN_DUP, "DUp" },
                      { BTN_DDOWN, "DDown" },
                  })) {
}

ControlDeck::ControlDeck() : ControlDeck(std::vector<CONTROLLERBUTTONS_T>()) {
}
#endif

#if !defined(NSO_RLGL)
OSContPad* ControlDeck::GetPads() {
    return mPads;
}
#endif

#if !defined(NSO_RLGL)   /* NSO: no ControlDeck is built under NSO_RLGL; pads come from the NSO hook */
void ControlDeck::WriteToPad(void* pad) {
    WriteToOSContPad((OSContPad*)pad);
}

void ControlDeck::WriteToOSContPad(OSContPad* pad) {
    SDL_PumpEvents();
    Ship::WheelHandler::GetInstance()->Update();

    if (AllGameInputBlocked()) {
        return;
    }

    mPads = pad;

    for (size_t i = 0; i < mPorts.size(); i++) {
        const std::shared_ptr<Ship::Controller> controller = mPorts[i]->GetConnectedController();

        if (controller != nullptr) {
            controller->ReadToPad(&pad[i]);
        }
    }
}
#endif
} // namespace LUS
#endif

#if defined(NSO_RLGL)   /* NSO: was in Utils.cpp; defining them here so Utils.cpp.o is not pulled */
#include "ship/utils/Utils.h"

namespace Ship {
namespace Math {
float clamp(float d, float min, float max) {
    const float t = d < min ? min : d;
    return t > max ? max : t;
}

#if !defined(NSO_RLGL)
size_t HashCombine(size_t lhs, size_t rhs) {
    if constexpr (sizeof(size_t) >= 8) {
        lhs ^= rhs + 0x517cc1b727220a95 + (lhs << 6) + (lhs >> 2);
    } else {
        lhs ^= rhs + 0x9e3779b9 + (lhs << 6) + (lhs >> 2);
    }
    return lhs;
}
#endif
} // namespace Math

#if !defined(NSO_RLGL)
std::vector<std::string> splitText(const std::string& text, char separator, bool keepQuotes) {
    std::vector<std::string> args;
    const size_t length = text.length();

    bool inQuotes = false;
    size_t from = 0;

    for (size_t i = 0; i < length; i++) {
        if (text[i] == '"') {
            inQuotes = !inQuotes;
        } else if (text[i] == separator && !inQuotes) {
            const size_t tokenLength = i - from;
            if (tokenLength > 0) {
                size_t start = from;
                size_t end = i;
                if (!keepQuotes && (end - start) >= 2 && text[start] == '"' && text[end - 1] == '"') {
                    start++;
                    end--;
                }

                if (end > start) {
                    args.emplace_back(text.substr(start, end - start));
                }
            }

            from = i + 1;
        }
    }

    if (from < length) {
        size_t start = from;
        size_t end = length;

        if (!keepQuotes && (end - start) >= 2 && text[start] == '"' && text[end - 1] == '"') {
            start++;
            end--;
        }

        if (end > start) {
            args.emplace_back(text.substr(start, end - start));
        }
    }

    return args;
}
#endif

#if !defined(NSO_RLGL)
std::string toLowerCase(std::string in) {
    std::string cpy(in);
    std::transform(cpy.begin(), cpy.end(), cpy.begin(), ::tolower);
    return cpy;
}
#endif
} // namespace Ship
#endif

#if defined(NSO_RLGL)   /* NSO: was in Config.cpp; defining them here so Config.cpp.o is not pulled */
#include "ship/config/Config.h"
#include "ship/utils/StringHelper.h"
#include <cctype>
#ifndef _MSC_VER
#define vsprintf_s vsprintf
#endif


namespace Ship {
Config::Config(std::string path) : mPath(std::move(path)), mIsNewInstance(false) {
    Reload();
}

Config::~Config() {
    SPDLOG_TRACE("destruct config");
}

std::string Config::FormatNestedKey(const std::string& key) {
    std::vector<std::string> dots = StringHelper::Split(key, ".");

    std::string tmp;
    if (dots.size() > 1) {
        for (const auto& dot : dots) {
            tmp += "/" + dot;
        }
    } else {
        tmp = "/" + dots[0];
    }

    return tmp;
}

nlohmann::json Config::Nested(const std::string& key) {
    std::vector<std::string> dots = StringHelper::Split(key, ".");
    if (!mFlattenedJson.is_object()) {
        return mFlattenedJson;
    }

    nlohmann::json gjson = mFlattenedJson.unflatten();

    if (dots.size() > 1) {
        for (auto& dot : dots) {
            if (dot == "*" || gjson.contains(dot)) {
                gjson = gjson[dot];
            }
        }
        return gjson;
    }

    return gjson[key];
}

std::string Config::GetString(const std::string& key, const std::string& defaultValue) {
    nlohmann::json n = Nested(key);
    if (n.is_string() && !n.get<std::string>().empty()) {
        return n;
    }

    return defaultValue;
}

#if !defined(NSO_RLGL)
float Config::GetFloat(const std::string& key, float defaultValue) {
    nlohmann::json n = Nested(key);
    if (n.is_number_float()) {
        return n;
    }

    return defaultValue;
}
#endif

bool Config::GetBool(const std::string& key, bool defaultValue) {
    nlohmann::json n = Nested(key);
    if (n.is_boolean()) {
        return n;
    }

    return defaultValue;
}

int32_t Config::GetInt(const std::string& key, int32_t defaultValue) {
    nlohmann::json n = Nested(key);
    if (n.is_number_integer()) {
        return n;
    }

    return defaultValue;
}

#if !defined(NSO_RLGL)
uint32_t Config::GetUInt(const std::string& key, uint32_t defaultValue) {
    nlohmann::json n = Nested(key);
    if (n.is_number_unsigned()) {
        return n;
    }

    return defaultValue;
}
#endif

#if !defined(NSO_RLGL)
bool Config::Contains(const std::string& key) {
    return !Nested(key).is_null();
}
#endif

void Config::SetString(const std::string& key, const std::string& value) {
    mFlattenedJson[FormatNestedKey(key)] = value;
}

void Config::SetFloat(const std::string& key, float value) {
    mFlattenedJson[FormatNestedKey(key)] = value;
}

void Config::SetBool(const std::string& key, bool value) {
    mFlattenedJson[FormatNestedKey(key)] = value;
}

void Config::SetInt(const std::string& key, int32_t value) {
    mFlattenedJson[FormatNestedKey(key)] = value;
}

void Config::SetUInt(const std::string& key, uint32_t value) {
    mFlattenedJson[FormatNestedKey(key)] = value;
}

#if !defined(NSO_RLGL)
void Config::Erase(const std::string& key) {
    mFlattenedJson.erase(FormatNestedKey(key));
}

#endif
#if !defined(NSO_RLGL)
void Config::SetBlock(const std::string& key, nlohmann::json block) {
    nlohmann::json gjson = mFlattenedJson.unflatten();
    if (key.find(".") != std::string::npos) {
        nlohmann::json* gjson2 = &gjson;
        std::vector<std::string> dots = StringHelper::Split(key, ".");
        if (dots.size() > 1) {
            size_t curDot = 0;
            for (auto& dot : dots) {
                if (curDot == dots.size() - 1) {
                    if (gjson2->contains(dot)) {
                        gjson2->at(dot) = block;
                        break;
                    } else {
                        gjson2->emplace(dot, block);
                        break;
                    }
                } else if (gjson2->contains(dot)) {
                    gjson2 = &gjson2->at(dot);
                    curDot++;
                }
            }
        }
    } else {
        gjson[key] = block;
    }
    mFlattenedJson = gjson.flatten();
    Save();
}
#endif

#if !defined(NSO_RLGL)
void Config::EraseBlock(const std::string& key) {
    nlohmann::json gjson = mFlattenedJson.unflatten();
    if (key.find(".") != std::string::npos) {
        nlohmann::json* gjson2 = &gjson;
        std::vector<std::string> dots = StringHelper::Split(key, ".");
        if (dots.size() > 1) {
            size_t curDot = 0;
            for (auto& dot : dots) {
                if (gjson2->contains(dot)) {
                    if (curDot == dots.size() - 1) {
                        gjson2->at(dot).clear();
                        gjson2->erase(dot);
                    } else {
                        gjson2 = &gjson2->at(dot);
                        curDot++;
                    }
                }
            }
        }
    } else {
        if (gjson.contains(key)) {
            gjson.erase(key);
        }
    }
    mFlattenedJson = gjson.flatten();
    Save();
}
#endif

#if !defined(NSO_RLGL)
void Config::Copy(const std::string& fromKey, const std::string& toKey) {
    auto nestedFromKey = FormatNestedKey(fromKey);
    auto nestedToKey = FormatNestedKey(toKey);
    if (mFlattenedJson.contains(nestedFromKey)) {
        mFlattenedJson[nestedToKey] = mFlattenedJson[nestedFromKey];
    }
}

#endif
#if defined(NSO_RLGL)   /* NSO: the config text is read and written by the host's raylib (LoadFileText / SaveFileText); nlohmann still does the JSON */
extern "C" bool FileExists(const char* fileName);
extern "C" char* LoadFileText(const char* fileName);
extern "C" void UnloadFileText(char* text);
extern "C" bool SaveFileText(const char* fileName, const char* text);

void Config::Reload() {
    if (mPath == "None" || !FileExists(mPath.c_str())) {   // was: !fs::exists(mPath) || !fs::is_regular_file(mPath)
        mIsNewInstance = true;
        mFlattenedJson = nlohmann::json::object();
        return;
    }
    char* text = LoadFileText(mPath.c_str());   // nullptr for an empty or unreadable file: parsed as "", which fails like an empty stream did

    mNestedJson = nlohmann::json::object();
    mFlattenedJson = nlohmann::json::object();
    try {
        mNestedJson = nlohmann::json::parse(std::string(text != nullptr ? text : ""));
        mFlattenedJson = mNestedJson.flatten();
    } catch (const nlohmann::json::exception& e) {
        SPDLOG_ERROR("Failed to parse config file {}: {}", mPath, e.what());
    } catch (const std::exception& e) { SPDLOG_ERROR("Unexpected error loading config file {}: {}", mPath, e.what()); }
    if (text != nullptr) {
        UnloadFileText(text);
    }
}

void Config::Save() {
    mNestedJson = mFlattenedJson.unflatten();
    SaveFileText(mPath.c_str(), mNestedJson.dump(4).c_str());
}
#else
void Config::Reload() {
    if (mPath == "None" || !fs::exists(mPath) || !fs::is_regular_file(mPath)) {
        mIsNewInstance = true;
        mFlattenedJson = nlohmann::json::object();
        return;
    }
    std::ifstream ifs(mPath);

    mNestedJson = nlohmann::json::object();
    mFlattenedJson = nlohmann::json::object();
    try {
        mNestedJson = nlohmann::json::parse(ifs);
        mFlattenedJson = mNestedJson.flatten();
    } catch (const nlohmann::json::exception& e) {
        SPDLOG_ERROR("Failed to parse config file {}: {}", mPath, e.what());
    } catch (const std::exception& e) { SPDLOG_ERROR("Unexpected error loading config file {}: {}", mPath, e.what()); }
}

void Config::Save() {
    std::ofstream file(mPath);
    mNestedJson = mFlattenedJson.unflatten();
    file << mNestedJson.dump(4);
}
#endif

template <typename T> std::vector<T> Config::GetArray(const std::string& key) {
    if (nlohmann::json tmp = Nested(key); tmp.is_array()) {
        return tmp.get<std::vector<T>>();
    }
    return std::vector<T>();
};

template <typename T> void Config::SetArray(const std::string& key, std::vector<T> array) {
    mFlattenedJson[FormatNestedKey(key)] = nlohmann::json(array);
}

nlohmann::json Config::GetNestedJson() {
    return mNestedJson;
}

#if !defined(NSO_RLGL)
bool Config::RegisterVersionUpdater(std::shared_ptr<ConfigVersionUpdater> versionUpdater) {
    auto [_, emplaced] = mVersionUpdaters.emplace(versionUpdater->GetVersion(), versionUpdater);
    return emplaced;
}
#endif

#if !defined(NSO_RLGL)
void Config::RunVersionUpdates() {
    for (auto [_, versionUpdater] : mVersionUpdaters) {
        uint32_t version = GetUInt("ConfigVersion", 0);
        if (version < versionUpdater->GetVersion()) {
            versionUpdater->Update(this);
            SetUInt("ConfigVersion", versionUpdater->GetVersion());
        }
    }
    Save();
}
#endif

#if !defined(NSO_RLGL)
ConfigVersionUpdater::ConfigVersionUpdater(uint32_t toVersion) : mVersion(toVersion) {
}

uint32_t ConfigVersionUpdater::GetVersion() {
    return mVersion;
}
#endif

} // namespace Ship

#if defined(NSO_RLGL)   /* NSO: the only linked StringHelper methods; was in StringHelper.cpp */
std::vector<std::string> StringHelper::Split(std::string s, const std::string& delimiter) {
    size_t pos_start = 0, pos_end, delim_len = delimiter.length();
    std::string token;
    std::vector<std::string> res;

    while ((pos_end = s.find(delimiter, pos_start)) != std::string::npos) {
        token = s.substr(pos_start, pos_end - pos_start);
        pos_start = pos_end + delim_len;
        res.push_back(token);
    }

    res.push_back(s.substr(pos_start));
    return res;
}

std::string StringHelper::Sprintf(const char* format, ...) {
    char buffer[32768];
    std::string output;
    va_list va;

    va_start(va, format);
    vsprintf_s(buffer, format, va);
    va_end(va);

    output = buffer;
    return output;
}

bool StringHelper::IEquals(const std::string& a, const std::string& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](char a, char b) { return tolower(a) == tolower(b); });
}
#endif

#if defined(NSO_RLGL)   /* NSO: was in ConsoleVariable.cpp; defining them here so ConsoleVariable.cpp.o is not pulled */
#include "ship/config/ConsoleVariable.h"

namespace Ship {

ConsoleVariable::ConsoleVariable() {
    Load();
}

ConsoleVariable::~ConsoleVariable() {
    SPDLOG_TRACE("destruct console variables");
}

std::shared_ptr<CVar> ConsoleVariable::Get(const char* name) {
    auto it = mVariables.find(name);
    return it != mVariables.end() ? it->second : nullptr;
}

int32_t ConsoleVariable::GetInteger(const char* name, int32_t defaultValue) {
    auto variable = Get(name);

    if (variable != nullptr && variable->Type == ConsoleVariableType::Integer) {
        return variable->Integer;
    }

    return defaultValue;
}

float ConsoleVariable::GetFloat(const char* name, float defaultValue) {
    auto variable = Get(name);

    if (variable != nullptr && variable->Type == ConsoleVariableType::Float) {
        return variable->Float;
    }

    return defaultValue;
}

#if !defined(NSO_RLGL)
const char* ConsoleVariable::GetString(const char* name, const char* defaultValue) {
    auto variable = Get(name);

    if (variable != nullptr && variable->Type == ConsoleVariableType::String) {
        return variable->String;
    }

    return defaultValue;
}

Color_RGBA8 ConsoleVariable::GetColor(const char* name, Color_RGBA8 defaultValue) {
    auto variable = Get(name);

    if (variable != nullptr && variable->Type == ConsoleVariableType::Color) {
        return variable->Color;
    } else if (variable != nullptr && variable->Type == ConsoleVariableType::Color24) {
        Color_RGBA8 temp;
        temp.r = variable->Color24.r;
        temp.g = variable->Color24.g;
        temp.b = variable->Color24.b;
        temp.a = 255;
        return temp;
    }

    return defaultValue;
}

Color_RGB8 ConsoleVariable::GetColor24(const char* name, Color_RGB8 defaultValue) {
    auto variable = Get(name);

    if (variable != nullptr && variable->Type == ConsoleVariableType::Color24) {
        return variable->Color24;
    } else if (variable != nullptr && variable->Type == ConsoleVariableType::Color) {
        Color_RGB8 temp;
        temp.r = variable->Color.r;
        temp.g = variable->Color.g;
        temp.b = variable->Color.b;
        return temp;
    }

    return defaultValue;
}
#endif

void ConsoleVariable::SetInteger(const char* name, int32_t value) {
    auto& variable = mVariables[name];
    if (variable == nullptr) {
        variable = std::make_shared<CVar>();
    }

    variable->Type = ConsoleVariableType::Integer;
    variable->Integer = value;
}

void ConsoleVariable::SetFloat(const char* name, float value) {
    auto& variable = mVariables[name];
    if (variable == nullptr) {
        variable = std::make_shared<CVar>();
    }

    variable->Type = ConsoleVariableType::Float;
    variable->Float = value;
}

void ConsoleVariable::SetString(const char* name, const char* value) {
    auto& variable = mVariables[name];
    if (variable == nullptr) {
        variable = std::make_shared<CVar>();
    }

    variable->Type = ConsoleVariableType::String;
    if (variable->String != nullptr) {
        free(variable->String);
    }
    variable->String = strdup(value);
}

void ConsoleVariable::SetColor(const char* name, Color_RGBA8 value) {
    auto& variable = mVariables[name];
    if (!variable) {
        variable = std::make_shared<CVar>();
    }

    variable->Type = ConsoleVariableType::Color;
    variable->Color = value;
}

void ConsoleVariable::SetColor24(const char* name, Color_RGB8 value) {
    auto& variable = mVariables[name];
    if (!variable) {
        variable = std::make_shared<CVar>();
    }

    variable->Type = ConsoleVariableType::Color24;
    variable->Color24 = value;
}

#if !defined(NSO_RLGL)
void ConsoleVariable::RegisterInteger(const char* name, int32_t defaultValue) {
    if (Get(name) == nullptr) {
        SetInteger(name, defaultValue);
    }
}

void ConsoleVariable::RegisterFloat(const char* name, float defaultValue) {
    if (Get(name) == nullptr) {
        SetFloat(name, defaultValue);
    }
}

void ConsoleVariable::RegisterString(const char* name, const char* defaultValue) {
    if (Get(name) == nullptr) {
        SetString(name, defaultValue);
    }
}

void ConsoleVariable::RegisterColor(const char* name, Color_RGBA8 defaultValue) {
    if (Get(name) == nullptr) {
        SetColor(name, defaultValue);
    }
}

void ConsoleVariable::RegisterColor24(const char* name, Color_RGB8 defaultValue) {
    if (Get(name) == nullptr) {
        SetColor24(name, defaultValue);
    }
}
#endif

#if !defined(NSO_RLGL)
void ConsoleVariable::ClearVariable(const char* name) {
    std::shared_ptr<Config> conf = Context::GetRawInstance()->GetConfig();
    auto var = Get(name);
    if (var != nullptr) {
        bool color = var->Type == ConsoleVariableType::Color || var->Type == ConsoleVariableType::Color24;
        if (color) {
            std::string a = StringHelper::Sprintf("%s.%s", name, "A");
            std::string b = StringHelper::Sprintf("%s.%s", name, "B");
            std::string g = StringHelper::Sprintf("%s.%s", name, "G");
            std::string r = StringHelper::Sprintf("%s.%s", name, "R");
            std::string t = StringHelper::Sprintf("%s.%s", name, "Type");
            mVariables.erase(a);
            mVariables.erase(b);
            mVariables.erase(g);
            mVariables.erase(r);
            mVariables.erase(t);
            conf->Erase(std::string("CVars.") + a);
            conf->Erase(std::string("CVars.") + b);
            conf->Erase(std::string("CVars.") + g);
            conf->Erase(std::string("CVars.") + r);
            conf->Erase(std::string("CVars.") + t);
        } else if (var->Type == ConsoleVariableType::String) {
            free(var->String);
            var->String = nullptr;
        }
    }
    mVariables.erase(name);
    conf->Erase(StringHelper::Sprintf("CVars.%s", name));
}
#endif

#if !defined(NSO_RLGL)
void ConsoleVariable::ClearBlock(const char* name) {
    std::shared_ptr<Config> conf = Context::GetRawInstance()->GetConfig();
    conf->EraseBlock(StringHelper::Sprintf("CVars.%s", name));
    Load();
}
#endif

#if !defined(NSO_RLGL)
void ConsoleVariable::CopyVariable(const char* from, const char* to) {
    auto& variableFrom = mVariables[from];
    if (!variableFrom) {
        return;
    }
    auto& variableTo = mVariables[to];
    if (!variableTo) {
        variableTo = std::make_shared<CVar>();
    }

    variableTo->Type = variableFrom->Type;
    switch (variableTo->Type) {
        case ConsoleVariableType::Integer:
            variableTo->Integer = variableFrom->Integer;
            break;
        case ConsoleVariableType::Float:
            variableTo->Float = variableFrom->Float;
            break;
        case ConsoleVariableType::String:
            if (variableTo->String != nullptr) {
                free(variableTo->String);
            }
            variableTo->String = strdup(variableFrom->String);
            break;
        case ConsoleVariableType::Color:
            variableTo->Color = variableFrom->Color;
            break;
        case ConsoleVariableType::Color24:
            variableTo->Color24 = variableFrom->Color24;
            break;
    }
}
#endif

void ConsoleVariable::Save() {
    std::shared_ptr<Config> conf = Context::GetRawInstance()->GetConfig();

    for (const auto& variable : mVariables) {
        const std::string key = StringHelper::Sprintf("CVars.%s", variable.first.c_str());

        if (variable.second->Type == ConsoleVariableType::String && variable.second != nullptr) {
            conf->SetString(key, variable.second->String);
        } else if (variable.second->Type == ConsoleVariableType::Integer) {
            conf->SetInt(key, variable.second->Integer);
        } else if (variable.second->Type == ConsoleVariableType::Float) {
            conf->SetFloat(key, variable.second->Float);
        } else if (variable.second->Type == ConsoleVariableType::Color ||
                   variable.second->Type == ConsoleVariableType::Color24) {
            auto keyStr = key.c_str();
            conf->SetUInt(StringHelper::Sprintf("%s.R", keyStr), variable.second->Type == ConsoleVariableType::Color
                                                                     ? variable.second->Color.r
                                                                     : variable.second->Color24.r);
            conf->SetUInt(StringHelper::Sprintf("%s.G", keyStr), variable.second->Type == ConsoleVariableType::Color
                                                                     ? variable.second->Color.g
                                                                     : variable.second->Color24.g);
            conf->SetUInt(StringHelper::Sprintf("%s.B", keyStr), variable.second->Type == ConsoleVariableType::Color
                                                                     ? variable.second->Color.b
                                                                     : variable.second->Color24.b);
            if (variable.second->Type == ConsoleVariableType::Color) {
                conf->SetUInt(StringHelper::Sprintf("%s.A", keyStr), variable.second->Color.a);
                conf->SetString(StringHelper::Sprintf("%s.Type", keyStr), "RGBA");
            } else {
                conf->SetString(StringHelper::Sprintf("%s.Type", keyStr), "RGB");
            }
        }
    }

    conf->Save();
}

void ConsoleVariable::Load() {
    std::shared_ptr<Config> conf = Context::GetRawInstance()->GetConfig();
    conf->Reload();
    if (!mVariables.empty()) {
        mVariables.clear();
    }

    LoadFromPath("", conf->GetNestedJson()["CVars"].items());

    LoadLegacy();
}

void ConsoleVariable::LoadFromPath(
    std::string path, nlohmann::detail::iteration_proxy<nlohmann::detail::iter_impl<nlohmann::json>> items) {
    if (!path.empty()) {
        path += ".";
    }

    for (const auto& item : items) {
        std::string itemPath = path + item.key();
        auto value = item.value();
        switch (value.type()) {
            case nlohmann::detail::value_t::array:
                break;
            case nlohmann::detail::value_t::object:
                if (value.contains("Type") && value["Type"].get<std::string>() == "RGBA") {
                    Color_RGBA8 clr;
                    clr.r = value["R"].get<uint8_t>();
                    clr.g = value["G"].get<uint8_t>();
                    clr.b = value["B"].get<uint8_t>();
                    clr.a = value["A"].get<uint8_t>();
                    SetColor(itemPath.c_str(), clr);
                } else if (value.contains("Type") && value["Type"].get<std::string>() == "RGB") {
                    Color_RGB8 clr;
                    clr.r = value["R"].get<uint8_t>();
                    clr.g = value["G"].get<uint8_t>();
                    clr.b = value["B"].get<uint8_t>();
                    SetColor24(itemPath.c_str(), clr);
                } else {
                    LoadFromPath(itemPath, value.items());
                }

                break;
            case nlohmann::detail::value_t::string:
                SetString(itemPath.c_str(), value.get<std::string>().c_str());
                break;
            case nlohmann::detail::value_t::boolean:
                SetInteger(itemPath.c_str(), value.get<bool>());
                break;
            case nlohmann::detail::value_t::number_unsigned:
            case nlohmann::detail::value_t::number_integer:
                SetInteger(itemPath.c_str(), value.get<int>());
                break;
            case nlohmann::detail::value_t::number_float:
                SetFloat(itemPath.c_str(), value.get<float>());
                break;
            default:;
        }
    }
}
#if defined(NSO_RLGL)   /* NSO: no legacy cvars.cfg to migrate (the format predates this port) */
void ConsoleVariable::LoadLegacy() {}
#else
void ConsoleVariable::LoadLegacy() {
    auto conf = Context::GetPathRelativeToAppDirectory("cvars.cfg");
    if (DiskFile::Exists(conf)) {
        const auto lines = DiskFile::ReadAllLines(conf);

        for (const std::string& line : lines) {
            std::vector<std::string> cfg = StringHelper::Split(line, " = ");
            if (line.empty()) {
                continue;
            }
            if (cfg.size() < 2) {
                continue;
            }

            if (cfg[1].find("\"") == std::string::npos && (cfg[1].find("#") != std::string::npos)) {
                std::string value(cfg[1]);
                value.erase(std::remove_if(value.begin(), value.end(), [](char c) { return c == '#'; }), value.end());
                auto splitTest = StringHelper::Split(value, "\r")[0];

                uint32_t val = std::stoul(splitTest, nullptr, 16);
                Color_RGBA8 clr;
                clr.r = val >> 24;
                clr.g = val >> 16;
                clr.b = val >> 8;
                clr.a = val & 0xFF;
                SetColor(cfg[0].c_str(), clr);
            }

            if (cfg[1].find("\"") != std::string::npos) {
                std::string value(cfg[1]);
                value.erase(std::remove(value.begin(), value.end(), '\"'), value.end());
                SetString(cfg[0].c_str(), strdup(value.c_str()));
            }
            if (Math::IsNumber<float>(cfg[1])) {
                SetFloat(cfg[0].c_str(), std::stof(cfg[1]));
            }
            if (Math::IsNumber<int>(cfg[1])) {
                SetInteger(cfg[0].c_str(), std::stoi(cfg[1]));
            }
        }

        fs::remove(conf);
    }
}
#endif
} // namespace Ship

#if defined(NSO_RLGL)   /* NSO: was in consolevariablebridge.cpp; the four used CVar bridge bodies so that TU is not pulled */
extern "C" {

int32_t CVarGetInteger(const char* name, int32_t defaultValue) {
    return Ship::Context::GetRawInstance()->GetConsoleVariables()->GetInteger(name, defaultValue);
}

float CVarGetFloat(const char* name, float defaultValue) {
    return Ship::Context::GetRawInstance()->GetConsoleVariables()->GetFloat(name, defaultValue);
}

void CVarSetInteger(const char* name, int32_t value) {
    Ship::Context::GetRawInstance()->GetConsoleVariables()->SetInteger(name, value);
}

void CVarSetFloat(const char* name, float value) {
    Ship::Context::GetRawInstance()->GetConsoleVariables()->SetFloat(name, value);
}

void CVarSave() {
    Ship::Context::GetRawInstance()->GetConsoleVariables()->Save();
}

}

#include "fast/Fast3dWindow.h"
#include "libultraship/bridge/windowbridge.h"
#include "fast/interpreter.h"
#include "fast/backends/gfx_sdl.h"
#include "fast/backends/gfx_dxgi.h"
#if defined(NSO_RLGL)
#include "fast/backends/gfx_rlgl.h"
#endif
#include "fast/backends/gfx_metal.h"
#include "fast/backends/gfx_direct3d_common.h"
#include "fast/backends/gfx_direct3d11.h"
#include "fast/backends/gfx_window_manager_api.h"
#include "fast/Fast3dGui.h"
#include "fast/backends/gfx_nso.h"
#include <fstream>

/* NSO: LoadFileText/UnloadFileText were declared extern "C" inside namespace Ship (Config::Reload). */
using Ship::LoadFileText;
using Ship::UnloadFileText;

namespace Fast {

extern void GfxSetInstance(std::shared_ptr<Interpreter> gfx);

#if defined(NSO_RLGL)   /* NSO: no Gui and no FastMouseStateManager; the window is built by Fast3dWindow() through Ship::Window() */
Fast3dWindow::Fast3dWindow() : Ship::Window() {
    mWindowManagerApi = nullptr;
    mRenderingApi = nullptr;
    mInterpreter = std::make_shared<Interpreter>();
    GfxSetInstance(mInterpreter);
}
#else
Fast3dWindow::Fast3dWindow(std::shared_ptr<Ship::Gui> gui, std::shared_ptr<FastMouseStateManager> mouseStateManager)
    : Ship::Window(gui, mouseStateManager) {
    mWindowManagerApi = nullptr;
    mRenderingApi = nullptr;
    mInterpreter = std::make_shared<Interpreter>();
    GfxSetInstance(mInterpreter);

#ifdef _WIN32
    AddAvailableWindowBackend(WindowBackend::FAST3D_DXGI_DX11);
#endif
#ifdef __APPLE__
    if (Metal_IsSupported()) {
        AddAvailableWindowBackend(WindowBackend::FAST3D_SDL_METAL);
    }
#endif
    AddAvailableWindowBackend(WindowBackend::FAST3D_SDL_OPENGL);
}

Fast3dWindow::Fast3dWindow(std::shared_ptr<Ship::Gui> gui)
#if defined(NSO_RLGL)
    : Fast3dWindow(gui, nullptr) {
#else
    : Fast3dWindow(gui, std::make_shared<FastMouseStateManager>()) {
#endif
}

#if !defined(NSO_RLGL)   /* NSO: no caller; they make_shared<Fast3dGui>, which would pull Fast3dGui into the module */
Fast3dWindow::Fast3dWindow(std::vector<std::shared_ptr<Ship::GuiWindow>> guiWindows)
    : Fast3dWindow(std::make_shared<Fast3dGui>(guiWindows)) {
}

Fast3dWindow::Fast3dWindow() : Fast3dWindow(std::vector<std::shared_ptr<Ship::GuiWindow>>()) {
}
#endif
#endif

Fast3dWindow::~Fast3dWindow() {
    SPDLOG_DEBUG("destruct fast3dwindow");
    mInterpreter->Destroy();
    delete mRenderingApi;
    delete mWindowManagerApi;
}

void Fast3dWindow::Init() {
    bool gameMode = false;

#ifdef __linux__
#if defined(NSO_RLGL)
    /* NSO: /etc/os-release is read by the host's raylib (LoadFileText), as Config does. nullptr is the same as ifstream not open. */
    if (char* text = LoadFileText("/etc/os-release")) {
        const char* p = text;
        while (*p != '\0') {
            const char* end = p;
            while (*end != '\0' && *end != '\n') {
                end++;
            }
            std::string line(p, end);
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            if (line.find("VARIANT_ID") != std::string::npos) {
                if (line.find("steamdeck") != std::string::npos) {
                    gameMode = std::getenv("XDG_CURRENT_DESKTOP") != nullptr &&
                               std::string(std::getenv("XDG_CURRENT_DESKTOP")) == "gamescope";
                }
                break;
            }
            p = (*end == '\n') ? end + 1 : end;
        }
        UnloadFileText(text);
    }
#else
    std::ifstream osReleaseFile("/etc/os-release");
    if (osReleaseFile.is_open()) {
        std::string line;
        while (std::getline(osReleaseFile, line)) {
            if (line.find("VARIANT_ID") != std::string::npos) {
                if (line.find("steamdeck") != std::string::npos) {
                    gameMode = std::getenv("XDG_CURRENT_DESKTOP") != nullptr &&
                               std::string(std::getenv("XDG_CURRENT_DESKTOP")) == "gamescope";
                }
                break;
            }
        }
    }
#endif
#elif defined(__ANDROID__) || defined(__IOS__)
    gameMode = true;
#endif

    bool isFullscreen;
    uint32_t width, height;
    int32_t posX, posY;

    isFullscreen =
        Ship::Context::GetRawInstance()->GetConfig()->GetBool("Window.Fullscreen.Enabled", false) || gameMode;
    posX = Ship::Context::GetRawInstance()->GetConfig()->GetInt("Window.PositionX", 100);
    posY = Ship::Context::GetRawInstance()->GetConfig()->GetInt("Window.PositionY", 100);

    if (isFullscreen) {
        width = Ship::Context::GetRawInstance()->GetConfig()->GetInt("Window.Fullscreen.Width", gameMode ? 1280 : 1920);
        height =
            Ship::Context::GetRawInstance()->GetConfig()->GetInt("Window.Fullscreen.Height", gameMode ? 800 : 1080);
    } else {
        width = Ship::Context::GetRawInstance()->GetConfig()->GetInt("Window.Width", 640);
        height = Ship::Context::GetRawInstance()->GetConfig()->GetInt("Window.Height", 480);
    }
#if !defined(NSO_RLGL)
    Ship::Context::GetRawInstance()->GetWindow()->SetFullscreenScancode(
        Ship::Context::GetRawInstance()->GetConfig()->GetInt("Shortcuts.Fullscreen", Ship::KbScancode::LUS_KB_F11));
    Ship::Context::GetRawInstance()->GetWindow()->SetMouseCaptureScancode(
        Ship::Context::GetRawInstance()->GetConfig()->GetInt("Shortcuts.MouseCapture", Ship::KbScancode::LUS_KB_F2));
#endif

    InitWindowManager();
    mGfxDebugger = std::make_shared<GfxDebugger>();
    mInterpreter->SetGfxDebugger(mGfxDebugger);
    mInterpreter->Init(mWindowManagerApi, mRenderingApi, Ship::Context::GetRawInstance()->GetName().c_str(),
                       isFullscreen, width, height, posX, posY);
#if !defined(NSO_RLGL)
    mWindowManagerApi->SetFullscreenChangedCallback(OnFullscreenChanged);
#endif
#if !defined(NSO_RLGL)
    mWindowManagerApi->SetKeyboardCallbacks(KeyDown, KeyUp, AllKeysUp);
#endif
#if !defined(NSO_RLGL)
    mWindowManagerApi->SetMouseCallbacks(MouseButtonDown, MouseButtonUp);
#endif

    SetTextureFilter((FilteringMode)Ship::Context::GetRawInstance()->GetConsoleVariables()->GetInteger(
        CVAR_TEXTURE_FILTER, FILTER_THREE_POINT));
}

int32_t Fast3dWindow::GetTargetFps() {
    return mInterpreter->GetTargetFps();
}

void Fast3dWindow::SetTargetFps(int32_t fps) {
    mInterpreter->SetTargetFps(fps);
}

void Fast3dWindow::SetMaximumFrameLatency(int32_t latency) {
    mInterpreter->SetMaxFrameLatency(latency);
}

#if !defined(NSO_RLGL)
void Fast3dWindow::GetPixelDepthPrepare(float x, float y) {
    mInterpreter->GetPixelDepthPrepare(x, y);
}

uint16_t Fast3dWindow::GetPixelDepth(float x, float y) {
    return mInterpreter->GetPixelDepth(x, y);
}
#endif

void Fast3dWindow::InitWindowManager() {
#if defined(NSO_RLGL)
    mRenderingApi = new GfxRenderingAPIRlgl();
    mWindowManagerApi = new GfxWindowBackendNSO();
#else
    SetWindowBackend(GetSavedWindowBackend());

    switch (GetWindowBackend()) {
#ifdef ENABLE_DX11
        case WindowBackend::FAST3D_DXGI_DX11:
            mWindowManagerApi = new GfxWindowBackendDXGI();
            mRenderingApi = new GfxRenderingAPIDX11(static_cast<GfxWindowBackendDXGI*>(mWindowManagerApi));
            break;
#endif
#ifdef ENABLE_OPENGL
        case WindowBackend::FAST3D_SDL_OPENGL:
            mRenderingApi = new GfxRenderingAPIOGL();
            if (NsoEmbedded()) {
                mWindowManagerApi = new GfxWindowBackendNSO();   /* NSO: no SDL window */
            } else {
                mWindowManagerApi = new GfxWindowBackendSDL2();
            }
            break;
#endif
#ifdef __APPLE__
        case WindowBackend::FAST3D_SDL_METAL:
            mRenderingApi = new GfxRenderingAPIMetal();
            mWindowManagerApi = new GfxWindowBackendSDL2();
            break;
#endif
        default:
            SPDLOG_ERROR("Could not load the correct rendering backend");
            break;
    }
#endif
}

void Fast3dWindow::SetTextureFilter(FilteringMode filteringMode) {
    mInterpreter->GetCurrentRenderingAPI()->SetTextureFilter(filteringMode);
}

#if !defined(NSO_RLGL)
void Fast3dWindow::EnableSRGBMode() {
    mInterpreter->mRapi->SetSrgbMode();
}
#endif

void Fast3dWindow::SetRendererUCode(UcodeHandlers ucode) {
    gfx_set_target_ucode(ucode);
}

void Fast3dWindow::Close() {
#if !defined(NSO_RLGL)
    mWindowManagerApi->Close();
#endif
}

void Fast3dWindow::RunGuiOnly() {
    mInterpreter->RunGuiOnly();
}

void Fast3dWindow::StartFrame() {
    mInterpreter->StartFrame();
}

void Fast3dWindow::EndFrame() {
    mInterpreter->EndFrame();
}

bool Fast3dWindow::IsFrameReady() {
    return mWindowManagerApi->IsFrameReady();
}

bool Fast3dWindow::DrawAndRunGraphicsCommands(Gfx* commands, const std::unordered_map<Mtx*, MtxF>& mtxReplacements) {
    std::shared_ptr<Window> wnd = Ship::Context::GetRawInstance()->GetWindow();

    // Skip dropped frames
    if (!wnd->IsFrameReady()) {
        return false;
    }

    if (NsoEmbedded()) {   /* NSO: no ImGui, no window; one draw into the host's texture */
        mInterpreter->StartFrame();
        mInterpreter->Run(commands, mtxReplacements);
        mInterpreter->EndFrame();
        return true;
    }

#if !defined(NSO_RLGL)   /* NSO: no Gui; the embedded branch above always returns first */
    auto gui = wnd->GetGui();
#endif
    // Setup mouse state manager
#if !defined(NSO_RLGL)
    wnd->GetMouseStateManager()->StartFrame();
#endif
    // Setup of the backend frames and draw initial Window and GUI menus
#if !defined(NSO_RLGL)
    gui->StartDraw();
#endif
    // Setup game framebuffers to match available window space
    mInterpreter->StartFrame();
    // Execute the games gfx commands
    mInterpreter->Run(commands, mtxReplacements);
    // Renders the game frame buffer to the final window and finishes the GUI
#if !defined(NSO_RLGL)
    gui->EndDraw();
#endif
    // Finalize swap buffers
    mInterpreter->EndFrame();

    return true;
}

void Fast3dWindow::HandleEvents() {
#if !defined(NSO_RLGL)
    mWindowManagerApi->HandleEvents();
#endif
}

void Fast3dWindow::SetCursorVisibility(bool visible) {
#if !defined(NSO_RLGL)
    mWindowManagerApi->SetCursorVisibility(visible);
#endif
}

uint32_t Fast3dWindow::GetWidth() {
    uint32_t width, height;
    int32_t posX, posY;
    mWindowManagerApi->GetDimensions(&width, &height, &posX, &posY);
    return width;
}

uint32_t Fast3dWindow::GetHeight() {
    uint32_t width, height;
    int32_t posX, posY;
    mWindowManagerApi->GetDimensions(&width, &height, &posX, &posY);
    return height;
}

float Fast3dWindow::GetAspectRatio() {
    return mInterpreter->mCurDimensions.aspect_ratio;
}

int32_t Fast3dWindow::GetPosX() {
    uint32_t width, height;
    int32_t posX, posY;
    mWindowManagerApi->GetDimensions(&width, &height, &posX, &posY);
    return posX;
}

int32_t Fast3dWindow::GetPosY() {
    uint32_t width, height;
    int32_t posX, posY;
    mWindowManagerApi->GetDimensions(&width, &height, &posX, &posY);
    return posY;
}

void Fast3dWindow::SetMousePos(Ship::Coords pos) {
    mWindowManagerApi->SetMousePos(pos.x, pos.y);
}

Ship::Coords Fast3dWindow::GetMousePos() {
    int32_t x, y;
    mWindowManagerApi->GetMousePos(&x, &y);
    return { x, y };
}

Ship::Coords Fast3dWindow::GetMouseDelta() {
    int32_t x, y;
    mWindowManagerApi->GetMouseDelta(&x, &y);
    return { x, y };
}

Ship::CoordsF Fast3dWindow::GetMouseWheel() {
    float x, y;
    mWindowManagerApi->GetMouseWheel(&x, &y);
    return { x, y };
}

bool Fast3dWindow::GetMouseState(Ship::MouseBtn btn) {
    return mWindowManagerApi->GetMouseState(static_cast<uint32_t>(btn));
}

void Fast3dWindow::SetMouseCapture(bool capture) {
    mWindowManagerApi->SetMouseCapture(capture);
}

bool Fast3dWindow::IsMouseCaptured() {
    return mWindowManagerApi->IsMouseCaptured();
}

uint32_t Fast3dWindow::GetCurrentRefreshRate() {
    uint32_t refreshRate;
    mWindowManagerApi->GetActiveWindowRefreshRate(&refreshRate);
    return refreshRate;
}

bool Fast3dWindow::SupportsWindowedFullscreen() {
#ifdef __APPLE__
    return false;
#endif

#if defined(NSO_RLGL)
    return true;
#else
    if (GetWindowBackend() == WindowBackend::FAST3D_SDL_OPENGL) {
        return true;
    }

    return false;
#endif
}

bool Fast3dWindow::CanDisableVerticalSync() {
#if defined(NSO_RLGL)
    return false;
#else
    return mWindowManagerApi->CanDisableVsync();
#endif
}

void Fast3dWindow::SetResolutionMultiplier(float multiplier) {
    mInterpreter->SetResolutionMultiplier(multiplier);
}

void Fast3dWindow::SetMsaaLevel(uint32_t value) {
    mInterpreter->SetMsaaLevel(value);
}

void Fast3dWindow::SetFullscreen(bool isFullscreen) {
#if !defined(NSO_RLGL)
    // Save current window position before fullscreening
    SaveWindowToConfig();
    mWindowManagerApi->SetFullscreen(isFullscreen);
#endif
}

bool Fast3dWindow::IsFullscreen() {
#if defined(NSO_RLGL)
    return false;
#else
    return mWindowManagerApi->IsFullscreen();
#endif
}

bool Fast3dWindow::IsRunning() {
    return mWindowManagerApi->IsRunning();
}

uintptr_t Fast3dWindow::GetGfxFrameBuffer() {
    return mInterpreter->mGfxFrameBuffer;
}

const char* Fast3dWindow::GetKeyName(int32_t scancode) {
#if defined(NSO_RLGL)
    return "";
#else
    return mWindowManagerApi->GetKeyName(scancode);
#endif
}

#if !defined(NSO_RLGL)
bool Fast3dWindow::KeyUp(int32_t scancode) {
    if (scancode == Ship::Context::GetRawInstance()->GetWindow()->GetFullscreenScancode()) {
        Ship::Context::GetRawInstance()->GetWindow()->ToggleFullscreen();
    }

    if (scancode == Ship::Context::GetRawInstance()->GetWindow()->GetMouseCaptureScancode()) {
        Ship::Context::GetRawInstance()->GetWindow()->GetMouseStateManager()->ToggleMouseCaptureOverride();
    }

    Ship::Context::GetRawInstance()->GetWindow()->SetLastScancode(-1);
    return Ship::Context::GetRawInstance()->GetControlDeck()->ProcessKeyboardEvent(
        Ship::KbEventType::LUS_KB_EVENT_KEY_UP, static_cast<Ship::KbScancode>(scancode));
}

bool Fast3dWindow::KeyDown(int32_t scancode) {
    bool isProcessed = Ship::Context::GetRawInstance()->GetControlDeck()->ProcessKeyboardEvent(
        Ship::KbEventType::LUS_KB_EVENT_KEY_DOWN, static_cast<Ship::KbScancode>(scancode));
    Ship::Context::GetRawInstance()->GetWindow()->SetLastScancode(scancode);

    return isProcessed;
}

void Fast3dWindow::AllKeysUp() {
    Ship::Context::GetRawInstance()->GetControlDeck()->ProcessKeyboardEvent(Ship::KbEventType::LUS_KB_EVENT_ALL_KEYS_UP,
                                                                            Ship::KbScancode::LUS_KB_UNKNOWN);
}
#endif

#if !defined(NSO_RLGL)
bool Fast3dWindow::MouseButtonUp(int button) {
    return Ship::Context::GetRawInstance()->GetControlDeck()->ProcessMouseButtonEvent(
        false, static_cast<Ship::MouseBtn>(button));
}

bool Fast3dWindow::MouseButtonDown(int button) {
    bool isProcessed = Ship::Context::GetRawInstance()->GetControlDeck()->ProcessMouseButtonEvent(
        true, static_cast<Ship::MouseBtn>(button));
    return isProcessed;
}

void Fast3dWindow::OnFullscreenChanged(bool isNowFullscreen) {
    std::shared_ptr<Window> wnd = Ship::Context::GetRawInstance()->GetWindow();

    // Re-save fullscreen enabled after
    Ship::Context::GetRawInstance()->GetConfig()->SetBool("Window.Fullscreen.Enabled", isNowFullscreen);
}
#endif

std::weak_ptr<Interpreter> Fast3dWindow::GetInterpreterWeak() const {
    return mInterpreter;
}

std::string Fast3dWindow::GetWindowBackendName() {
#if defined(NSO_RLGL)
    return "OpenGL";
#else
    switch (GetWindowBackend()) {
        case WindowBackend::FAST3D_DXGI_DX11:
            return "DirectX 11";
        case WindowBackend::FAST3D_SDL_OPENGL:
            return "OpenGL";
        case WindowBackend::FAST3D_SDL_METAL:
            return "Metal";
        default:
            return "";
    }
#endif
}

void Fast3dWindow::SetCurrentDimensions(uint32_t width, uint32_t height) {
#if !defined(NSO_RLGL)
    SetCurrentDimensions(width, height, GetPosX(), GetPosY());
#endif
}

void Fast3dWindow::SetCurrentDimensions(uint32_t width, uint32_t height, int32_t posX, int32_t posY) {
#if !defined(NSO_RLGL)
    mWindowManagerApi->SetDimensions(width, height, posX, posY);
    SaveWindowToConfig();
#endif
}

void Fast3dWindow::SetCurrentDimensions(bool isFullscreen, uint32_t width, uint32_t height) {
#if !defined(NSO_RLGL)
    SetCurrentDimensions(isFullscreen, width, height, GetPosX(), GetPosY());
#endif
}

void Fast3dWindow::SetCurrentDimensions(bool isFullscreen, uint32_t width, uint32_t height, int32_t posX,
                                        int32_t posY) {
#if !defined(NSO_RLGL)
    auto config = Ship::Context::GetRawInstance()->GetConfig();
    if (!isFullscreen) {
        config->SetInt("Window.Width", static_cast<int32_t>(width));
        config->SetInt("Window.Height", static_cast<int32_t>(height));
        config->SetInt("Window.PositionX", posX);
        config->SetInt("Window.PositionY", posY);
    } else {
        config->SetInt("Window.Fullscreen.Width", static_cast<int32_t>(width));
        config->SetInt("Window.Fullscreen.Height", static_cast<int32_t>(height));
    }
    mWindowManagerApi->SetFullscreen(isFullscreen);
    mWindowManagerApi->SetDimensions(width, height, posX, posY);
    SaveWindowToConfig();
#endif
}

Ship::WindowRect Fast3dWindow::GetPrimaryMonitorRect() {
#if defined(NSO_RLGL)
    return Ship::WindowRect{ 0, 0, 0, 0 };   // Left, Top, Right, Bottom
#else
    return mWindowManagerApi->GetPrimaryMonitorRect();
#endif
}

std::shared_ptr<GfxDebugger> Fast3dWindow::GetGfxDebugger() const {
    return mGfxDebugger;
}

#if defined(NSO_RLGL)   /* NSO: was in GfxDebugger.cpp; defining them here so GfxDebugger.cpp.o is not pulled */

void GfxDebugger::ResumeGame() {
    mIsDebugging = false;
    mIsDebuggingRequested = false;
    mDlist = nullptr;
}

const F3DGfx* GfxDebugger::GetDisplayList() const {
    return mDlist;
}

const std::vector<const F3DGfx*>& GfxDebugger::GetBreakPoint() const {
    return mBreakPoint;
}

void GfxDebugger::SetBreakPoint(const std::vector<const F3DGfx*>& bp) {
    mBreakPoint = bp;
}

void GfxDebugger::RequestDebugging() {
    mIsDebuggingRequested = true;
}
bool GfxDebugger::IsDebugging() const {
    return mIsDebugging;
}
bool GfxDebugger::IsDebuggingRequested() const {
    return mIsDebuggingRequested;
}

void GfxDebugger::DebugDisplayList(F3DGfx* cmds) {
    mDlist = cmds;
    mIsDebuggingRequested = false;
    mIsDebugging = true;
    mBreakPoint = { cmds };
}

bool GfxDebugger::HasBreakPoint(const std::vector<const F3DGfx*>& path) const {
    if (path.size() != mBreakPoint.size())
        return false;

    for (size_t i = 0; i < path.size(); i++) {
        if (path[i] != mBreakPoint[i]) {
            return false;
        }
    }

    return true;
}

#endif
} // namespace Fast

#if defined(NSO_RLGL)   /* NSO: was in gfxdebuggerbridge.cpp; defining them here so gfxdebuggerbridge.cpp.o is not pulled */
static std::shared_ptr<Fast::GfxDebugger> GetGfxDebugger() {
    auto window = std::dynamic_pointer_cast<Fast::Fast3dWindow>(Ship::Context::GetRawInstance()->GetWindow());
    return window ? window->GetGfxDebugger() : nullptr;
}

extern "C" {

void GfxDebuggerRequestDebugging() {}

bool GfxDebuggerIsDebugging() {
    auto dbg = GetGfxDebugger();
    return dbg ? dbg->IsDebugging() : false;
}

bool GfxDebuggerIsDebuggingRequested() {
    auto dbg = GetGfxDebugger();
    return dbg ? dbg->IsDebuggingRequested() : false;
}

void GfxDebuggerDebugDisplayList(void* cmds) {
    if (auto dbg = GetGfxDebugger()) {
        dbg->DebugDisplayList((Fast::F3DGfx*)cmds);
    }
}

}
#endif

#if defined(NSO_RLGL)   /* NSO: was in Window.cpp; defining them here so Window.cpp.o is not pulled */
namespace Ship {

Window::Window() {   // NSO: no Gui and no mouse state manager
#if !defined(NSO_RLGL)
    mMouseStateManager = nullptr;
#endif
    mConfig = Context::GetRawInstance()->GetConfig();
}

#if !defined(NSO_RLGL)
Window::Window(std::shared_ptr<Gui> gui)
#if defined(NSO_RLGL)
    : Window(gui, nullptr) {
#else
    : Window(gui, std::make_shared<MouseStateManager>()) {
#endif
}
#endif


Window::~Window() {
#if !defined(NSO_RLGL)   /* NSO: the Gui is null and ShutDownImGui was empty */
    mGui->ShutDownImGui(this);
#endif
    SPDLOG_DEBUG("destruct window");
}

#if !defined(NSO_RLGL)
void Window::ToggleFullscreen() {
    SetFullscreen(!IsFullscreen());
}
#endif

#if !defined(NSO_RLGL)
float Window::GetCurrentAspectRatio() {
    return (float)GetWidth() / (float)GetHeight();
}
#endif

#if !defined(NSO_RLGL)
int32_t Window::GetLastScancode() {
    return mLastScancode;
}

void Window::SetLastScancode(int32_t scanCode) {
    mLastScancode = scanCode;
}
#endif

#if !defined(NSO_RLGL)
std::shared_ptr<Gui> Window::GetGui() {
    return mGui;
}
#endif

void Window::SaveWindowToConfig() {
    // This accepts conf in because it can be run in the destruction of LUS.
    mConfig->SetBool("Window.Fullscreen.Enabled", IsFullscreen());
    if (IsFullscreen()) {
        mConfig->SetInt("Window.Fullscreen.Width", (int32_t)GetWidth());
        mConfig->SetInt("Window.Fullscreen.Height", (int32_t)GetHeight());
    } else {
        mConfig->SetInt("Window.Width", (int32_t)GetWidth());
        mConfig->SetInt("Window.Height", (int32_t)GetHeight());
        mConfig->SetInt("Window.PositionX", GetPosX());
        mConfig->SetInt("Window.PositionY", GetPosY());
    }
}

#if !defined(NSO_RLGL)
int32_t Window::GetWindowBackend() {
    return mWindowBackend;
}
#endif

#if !defined(NSO_RLGL)
std::shared_ptr<std::vector<int32_t>> Window::GetAvailableWindowBackends() {
    return mAvailableWindowBackends;
}
#endif

#if !defined(NSO_RLGL)
bool Window::IsAvailableWindowBackend(int32_t backendId) {
    if (backendId < 0) {
        return false;
    }

    return std::find(mAvailableWindowBackends->begin(), mAvailableWindowBackends->end(), backendId) !=
           mAvailableWindowBackends->end();
}
#endif

#if !defined(NSO_RLGL)
bool Window::ShouldAutoCaptureMouse() {
    return mMouseStateManager->ShouldAutoCaptureMouse();
}
#endif

#if !defined(NSO_RLGL)
void Window::SetAutoCaptureMouse(bool capture) {
    mMouseStateManager->SetAutoCaptureMouse(capture);
}
#endif

#if !defined(NSO_RLGL)
bool Window::ShouldForceCursorVisibility() {
    return mMouseStateManager->ShouldForceCursorVisibility();
}
#endif

#if !defined(NSO_RLGL)
void Window::SetForceCursorVisibility(bool visible) {
    mMouseStateManager->SetForceCursorVisibility(visible);
}
#endif

#if !defined(NSO_RLGL)
int32_t Window::GetFullscreenScancode() {
    return mFullscreenScancode;
}

int32_t Window::GetMouseCaptureScancode() {
    return mMouseCaptureScancode;
}

void Window::SetFullscreenScancode(int32_t scancode) {
    mFullscreenScancode = scancode;
}

void Window::SetMouseCaptureScancode(int32_t scancode) {
    mMouseCaptureScancode = scancode;
}

std::shared_ptr<MouseStateManager> Window::GetMouseStateManager() {
    return mMouseStateManager;
}
#endif

#if !defined(NSO_RLGL)
void Window::SetWindowBackend(int32_t backend) {
    mWindowBackend = backend;
    mConfig->SetInt("Window.Backend.Id", GetWindowBackend());
    mConfig->SetString("Window.Backend.Name", GetWindowBackendName());
    mConfig->Save();
}
#endif

#if !defined(NSO_RLGL)
void Window::AddAvailableWindowBackend(int32_t backend) {
    mAvailableWindowBackends->push_back(backend);
}

int32_t Window::GetSavedWindowBackend() {
    auto backendId = mConfig->GetInt("Window.Backend.Id", -1);
    if (IsAvailableWindowBackend(backendId)) {
        return backendId;
    }

    SPDLOG_TRACE(
        "Could not find available WindowBackend matching id from config file ({}). Returning default WindowBackend.",
        backendId);

    if (mAvailableWindowBackends && !mAvailableWindowBackends->empty()) {
        return mAvailableWindowBackends->front();
    }
    return -1;
}
#endif

std::string Window::GetWindowBackendName() {
    return "";
}
} // namespace Ship

extern "C" {

#if !defined(NSO_RLGL)
uint32_t WindowGetWidth() { return 0; }

uint32_t WindowGetHeight() { return 0; }

float WindowGetAspectRatio() { return 4.0f / 3.0f; }
#endif

bool WindowIsRunning() {
    return Ship::Context::GetRawInstance()->GetWindow()->IsRunning();
}

#if !defined(NSO_RLGL)
int32_t WindowGetPosX() { return 0; }

int32_t WindowGetPosY() { return 0; }

bool WindowIsFullscreen() { return false; }
#endif

}
#endif
#endif
#endif
#endif
#endif
