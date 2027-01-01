"""Prepare a private copy of VST3 SDK 3.8.1 build 84 for Debian 13 MinGW-w64.

The original SDK and copyright notices stay intact. No part of the native
Windows or Linux build requires this compatibility step.
"""

import argparse
from pathlib import Path
import shutil
import tempfile


def substitute(path, old, new, expected=1):
    text = path.read_text(encoding="utf-8")
    if text.count(old) != expected:
        raise ValueError(f"Unexpected SDK revision in {path}")
    path.write_text(text.replace(old, new), encoding="utf-8")


def adapt(root):
    # MinGW exposes the Windows aligned allocator. Icon setup and standalone
    # GUI applications require a Windows shell on the build machine.
    substitute(root / "public.sdk/source/vst/utility/alignedalloc.h", "_MSC_VER", "_WIN32", 3)
    substitute(
        root / "cmake/modules/SMTG_VstGuiSupport.cmake",
        "set(VSTGUI_STANDALONE ON)",
        "set(VSTGUI_STANDALONE OFF)",
    )
    substitute(
        root / "cmake/modules/SMTG_AddSMTGLibrary.cmake",
        "if(EXISTS ${SMTG_PACKAGE_ICON_PATH})",
        "if(NOT CMAKE_CROSSCOMPILING AND EXISTS ${SMTG_PACKAGE_ICON_PATH})",
    )
    with (root / "public.sdk/samples/vst-hosting/validator/CMakeLists.txt").open(
        "a", encoding="utf-8"
    ) as stream:
        stream.write("target_link_options(validator PRIVATE -municode)\n")

    platform = root / "vstgui4/vstgui/lib/platform/win32"
    file = platform / "win32frame.cpp"
    file.write_text("#include <locale>\n" + file.read_text(encoding="utf-8"), encoding="utf-8")
    substitute(
        platform / "direct2d/d2dfont.cpp", "fs->GetMatchingFonts (name", "fs->GetMatchingFonts_ (name"
    )

    # These MinGW headers predate IDCompositionVisual3. Disable just the visual
    # opacity animation. Strata draws a single opaque canvas.
    file = platform / "win32directcomposition.cpp"
    text = file.read_text(encoding="utf-8")
    start = "COM::Ptr<IDCompositionVisual3> vis3;"
    cut = text.index(start)
    text = text[:cut] + text[text.index("timer.stop ();", cut) :]
    cut = text.index(start)
    text = text[:cut] + "return o == 1.f;" + text[text.index("\n}", cut) :]
    file.write_text(text, encoding="utf-8")

    # VSTGUI uses Microsoft's PPL for background tasks. Keep the dependency
    # chain for serial queues, with standard C++ futures and worker threads.
    file = platform / "win32taskexecutor.cpp"
    text = file.read_text(encoding="utf-8").replace("#include <ppltasks.h>", "#include <future>")
    text = text[: text.index("struct TaskWrapper")] + text[text.index("struct Queue") :]
    text = text.replace("auto tw = std::make_shared<Detail::TaskWrapper> (", "std::thread (")
    text = text.replace("});\n\t\ttw->schedule ();", "}).detach ();")
    cut = text.index("if (hasTask)")
    text = (
        text[:cut]
        + """auto previous = ctask;
        std::packaged_task<void()> run ([previous, fn = std::move(t)] () {
            if (previous.valid()) previous.wait();
            fn();
        });
        ctask = run.get_future().share();
        std::thread (std::move(run)).detach();"""
        + text[text.index("\n\t}\n\nprivate:", cut) :]
    )
    text = text.replace("mutable bool hasTask {false};", "")
    text = text.replace("mutable concurrency::task<void> ctask;", "mutable std::shared_future<void> ctask;")
    file.write_text(text, encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    src = args.sdk.resolve()
    output = args.output.resolve()
    if not (src / "vstgui4/vstgui/lib/platform/win32").is_dir():
        parser.error("Supply an SDK including the vstgui4 submodule")
    if output.exists() or output.is_relative_to(src):
        parser.error("Choose a new output directory outside the SDK source")
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as staging:
        tree = Path(staging) / "copy"
        shutil.copytree(src, tree, ignore=shutil.ignore_patterns(".git"))
        adapt(tree)
        tree.rename(output)
    print(output)
