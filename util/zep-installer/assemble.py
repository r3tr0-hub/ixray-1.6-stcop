"""Reproduce the Windows SDK package from the checked-in installer and verified official inputs."""
import argparse
import concurrent.futures
import hashlib
import os
from pathlib import Path
import shutil
import struct
import subprocess
import time
import urllib.request
from zipfile import ZipFile

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
UPSTREAM = "4d61c6a1c2c19d6a6c1bb4cd9bad0904457e8548"
BASELINE = "033fc863e6031517e734ef61ea90ad374467d2e6"
WORK = Path(os.environ["RUNNER_TEMP"]) / "zep"
CACHE = WORK / "downloads"
STAGE = WORK / "setup"
PAYLOAD = STAGE / "payload"
VULKAN = "https://sdk.lunarg.com/sdk/download/1.4.363.0/windows/VulkanRT-X64-1.4.363.0-"
NIGHTLY = "https://nightly.link/ixray-team/ixray-1.6-stcop/actions/runs"
VC = "9c02c9ed120f671b900e6b9471d890e3b2414117a7e53f4ae2e855466fa2b7c9"
# Nightly.Link retrieves the public GitHub Actions ZIP. SHA256 pins the original artifact bytes.
INPUTS = {
    "cop-baseline.zip": (f"https://codeload.github.com/ixray-team/ixray-multiplatform-assets/zip/{BASELINE}", "8ae951d76a29dcc5794f6cb51d2624706673151f0b3d692db9b547def1f6b45f"),
    "editors-cop.zip": (f"{NIGHTLY}/48841694389/editors-publish-cop-windows-2022-x64-{UPSTREAM}.zip", "5ea5a584a0124863148ca89f24d216b6d06ac4228ff9e0c5c889a7512a712e9d"),
    "utilities.zip": (f"{NIGHTLY}/48841694347/utilities-publish-windows-2022-x64-{UPSTREAM}.zip", "63fff53054c7a9a9d87a57106666e4ac24671ded903cbc6bf6041d620a53ebcf"),
    "plugins.zip": (f"{NIGHTLY}/48841694639/plugins-binaries-windows-2022-x64-Release-{UPSTREAM}.zip", "4b2a263ba4ea465926a242438243a59874d2e7a91ccf50c6add146a5c5567997"),
    "nsis.zip": ("https://downloads.sourceforge.net/project/nsis/NSIS%203/3.11/nsis-3.11.zip", "c7d27f780ddb6cffb4730138cd1591e841f4b7edb155856901cdf5f214394fa1"),
    "VC_redist.x64.exe": (f"https://download.visualstudio.microsoft.com/download/pr/78d061c5-9ef3-42ab-98ed-3309d1095dc4/{VC.upper()}/VC_redist.x64.exe", VC),
    "VulkanRT-X64-1.4.363.0-Installer.exe": (VULKAN + "Installer.exe", "3f03bda2522d1d10d05461ce8a47364f9af6f5dc8642b7c45e43943dba164303"),
    "vulkan-components.zip": (VULKAN + "Components.zip", "a25a927aa8b9f0371048f1861cf88ac3b9bc9b1fb332c42d897c8ab32695769a"),
    "DLSS-LICENSE.txt": ("https://raw.githubusercontent.com/NVIDIA/DLSS/v310.9.1/LICENSE.txt", "d4216e39ebef5f9b50a6712ebb37beeb5379862a67733a9999c651f21592aaf0"),
}


def digest(path):
    with path.open("rb") as source:
        checksum = hashlib.sha256()
        for chunk in iter(lambda: source.read(1024 * 1024), b""):
            checksum.update(chunk)
        return checksum.hexdigest()


def fetch(name):
    target = CACHE / name
    url, expected = INPUTS[name]
    if target.is_file() and digest(target) == expected:
        return
    for attempt in range(3):
        part = target.with_name(name + ".part")
        try:
            request = urllib.request.Request(url, headers={"User-Agent": "IX-Ray SDK packaging"})
            with urllib.request.urlopen(request, timeout=90) as response, part.open("wb") as out:
                shutil.copyfileobj(response, out)
            if digest(part) != expected:
                raise ValueError(f"{name}: downloaded bytes differ from official SHA256")
            part.replace(target)
            return
        except (OSError, ValueError) as error:
            part.unlink(missing_ok=True)
            if attempt == 2:
                raise
            print(f"{name}: retry after {type(error).__name__}", flush=True)
            time.sleep(3)


def unpack(name, destination, accept):
    with ZipFile(CACHE / name) as archive:
        for item in archive.infolist():
            if not item.is_dir() and accept(item.filename):
                archive.extract(item, destination)


def copy(source, destination):
    destination.parent.mkdir(exist_ok=True, parents=True)
    shutil.copyfile(source, destination)


def add_cop_baseline():
    # Upstream publishes a difference against this set. Keep every file from the
    # editor release and fill the remaining paths from its original CoP baseline.
    prefix = f"ixray-multiplatform-assets-{BASELINE}/"
    gamedata_prefix = prefix + "gamedata_cop/"
    notices = PAYLOAD / "licenses/CoP-assets"
    notices.mkdir(parents=True)
    with ZipFile(CACHE / "cop-baseline.zip") as archive:
        for item in archive.infolist():
            if item.is_dir() or not item.filename.startswith(gamedata_prefix):
                continue
            destination = PAYLOAD / "gamedata" / item.filename[len(gamedata_prefix):]
            if destination.exists():
                continue
            destination.parent.mkdir(parents=True, exist_ok=True)
            with archive.open(item) as source, destination.open("wb") as target:
                shutil.copyfileobj(source, target)
        for name in ("README.md", "LICENSE.txt"):
            (notices / name).write_bytes(archive.read(prefix + name))
    (notices / "SOURCE.txt").write_text(
        "Call of Pripyat assets from IX-Ray Team's ixray-multiplatform-assets repository.\n"
        "Credits: GSC Game World, IX-Ray Team and contributors.\n"
        f"https://github.com/ixray-team/ixray-multiplatform-assets/tree/{BASELINE}/gamedata_cop\n"
        "CC BY-NC-SA 4.0 unless otherwise specified. https://creativecommons.org/licenses/by-nc-sa/4.0/\n"
        "The original CoP files are copied unchanged. Where the IX-Ray editor release supplies the same path, "
        "this distribution uses the editor release's version. See the accompanying original notices.\n",
        encoding="utf-8",
    )


def pack():
    for name, (_, expected) in INPUTS.items():
        if digest(CACHE / name) != expected:
            raise ValueError(f"Unverified package input: {name}")
    STAGE.mkdir(parents=True)
    PAYLOAD.mkdir()
    unpack("editors-cop.zip", PAYLOAD, lambda n: not n.startswith("bin/"))
    add_cop_baseline()
    copy(REPO / "rawdata/level_imgui_default.ini", PAYLOAD / "rawdata/level_imgui_default.ini")
    unpack("utilities.zip", PAYLOAD / "utilities", lambda n: n.startswith("bin/"))
    with ZipFile(CACHE / "plugins.zip") as archive:
        maya = PAYLOAD / "DCC" / "Maya"
        maya.mkdir(parents=True)
        for year in range(2024, 2028):
            name = f"ixray_maya_tools_{year}.mll"
            (maya / name).write_bytes(archive.read("build/x64/Plugins-Windows/bin/Release/" + name))
        (maya / "xray_re_object_options.mel").write_bytes(archive.read("src/plugins/Maya/xray_re_object_options.mel"))
    copy(HERE / "Maya.txt", maya / "README.txt")
    max_dir = PAYLOAD / "DCC" / "3dsMax"
    copy(REPO / "src/plugins/Max/xrTools.ObjectImport.ms", max_dir / "xrTools.ObjectImport.ms")
    copy(HERE / "Max.txt", max_dir / "README.txt")
    for relative in ("LICENSE.md", "doc/LICENSE.rus.md", "doc/NVIDIA-Dependencies.txt"):
        source = REPO / relative
        copy(source, PAYLOAD / "licenses" / source.name)
    copy(CACHE / "DLSS-LICENSE.txt", PAYLOAD / "licenses/DLSS-LICENSE.txt")
    with ZipFile(HERE / "ThirdParty-Licenses.zip") as notices:
        notices.extractall(PAYLOAD / "licenses/ThirdParty")
    copy(HERE / "SDK-ZEP.txt", PAYLOAD / "SDK-ZEP.txt")
    for name in ("VC_redist.x64.exe", "VulkanRT-X64-1.4.363.0-Installer.exe"):
        copy(CACHE / name, PAYLOAD / "redistributables" / name)
    native = WORK / "native"
    for file in native.iterdir():
        if file.suffix.lower() in (".dll", ".exe"):
            copy(file, PAYLOAD / "bin" / file.name)
    exe = (PAYLOAD / "bin/LevelEditor.exe").read_bytes()
    pe = struct.unpack_from("<I", exe, 60)[0]
    if exe[:2] != b"MZ" or exe[pe:pe+6] != b"PE\0\0\x64\x86" or exe[pe+24:pe+26] != b"\x0b\x02":
        raise ValueError("Editor is not a PE32+ AMD64 binary")
    for marker in (b"LE_ADD_TIMING", b"Common\\Level Backup\\Enabled", b"interval_minutes"):
        if marker not in exe:
            raise ValueError(f"Missing editor patch marker: {marker!r}")
    for path in ("bin/xrECore.dll", "bin/xrRender_R4.dll", "utilities/bin/xrLevelBuilder.exe",
                 "utilities/bin/xrCompress.exe", "utilities/bin/CuTrace.ptx", "ActorEditorLevel.cform", "fs.ltx",
                 "gamedata/gamemtl.xr", "gamedata/lanims.xr", "gamedata/particles.xr", "gamedata/senvironment.xr",
                 "gamedata/shaders.xr", "gamedata/shaders_xrlc.xr", "gamedata/configs/weapons/weapons.ltx",
                 "gamedata/shaders/d3d11/stub_default.xml", "gamedata/shaders/d3d11/stub_default.vs.hlsl",
                 "gamedata/shaders/d3d11/stub_default.ps.hlsl", "gamedata/textures/ed/ed_not_existing_texture.dds"):
        if not (PAYLOAD / path).is_file():
            raise ValueError(f"Incomplete SDK payload: {path}")
    unpack("nsis.zip", WORK / "tools", lambda n: True)
    unpack("vulkan-components.zip", WORK / "vulkan", lambda n: n.endswith("/x64/vulkan-1.dll"))
    license_paths = (PAYLOAD / "licenses/LICENSE.rus.md", PAYLOAD / "licenses/CoP-assets/SOURCE.txt",
                     PAYLOAD / "licenses/CoP-assets/LICENSE.txt", PAYLOAD / "licenses/NVIDIA-Dependencies.txt",
                     PAYLOAD / "utilities/bin/licenses/NVIDIA/CUDA-cuda_cudart.txt", PAYLOAD / "utilities/bin/licenses/NVIDIA/OptiX-EULA.txt")
    intro = ("Условия использования комплектующих\n\nВ комплект входят редакторы IX-Ray, а также компилятор с компонентами CUDA и OptiX. "
             "При установке применяются приведённые далее условия для соответствующих компонентов.")
    (STAGE / "terms.txt").write_text("\n\n".join([intro] + [path.read_text("utf-8-sig") for path in license_paths]), encoding="utf-8-sig")
    copy(HERE / "setup.nsi", STAGE / "setup.nsi")
    subprocess.run([WORK / "tools/nsis-3.11/makensis.exe", "/V2", "setup.nsi"], cwd=STAGE, check=True)
    publish = WORK / "publish"
    publish.mkdir()
    name = "IXRay_SDK_ZEP_Setup_x64.exe"
    setup = (STAGE / name).replace(publish / name)
    (publish / "SHA256SUMS.txt").write_text(f"{digest(setup)}  {name}\n", encoding="ascii")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("step", choices=("download", "pack"))
    if parser.parse_args().step == "download":
        CACHE.mkdir(parents=True, exist_ok=True)
        with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
            list(pool.map(fetch, INPUTS))
    else:
        pack()
