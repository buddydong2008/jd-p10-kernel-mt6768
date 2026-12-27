# SPDX-License-Identifier: GPL-2.0
"""Test the actual pair callbacks with a fake kernel. An original ACF is optional."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile


PIN = "c104c7d8592f1fdacca4d13287cecd09773b2457189bbddf9fea4349d6bbdc73"
MUSIC = "096e4105f5dcdc6b236069c7ebd7d49643463807c765b1d7b6dfd6479619ec81"
HERE = Path(__file__).resolve().parent


def check(ok, why):
    if not ok:
        raise ValueError(why)


def profiles(acf, source):
    block = source.split("static const u8 acf_sha256[] = {", 1)[1].split("};", 1)[0]
    check(bytes(int(x, 16) for x in re.findall(r"0x[0-9a-f]{2}", block)).hex() == PIN, "driver digest")
    if acf is None:
        return bytes((43*x+11) & 255 for x in range(2376))
    raw = acf.read_bytes()
    check(len(raw) == 2376 and sha256(raw).hexdigest() == PIN, "requires original JD P10 A1901 ACF")
    for base in (1280, 1916):
        check(sha256(raw[base:base+76]).hexdigest() == MUSIC, "Music payload")
    check(raw[1420:1422] == raw[2056:2058] == b"\x01\x00", "Off records")
    return raw


def main(root, acf):
    source = (root/"sound/soc/mediatek/mt6768/jd-p10-aw.c").read_text(encoding="utf8")
    machine = (root/"sound/soc/mediatek/mt6768/mt6768-mt6358.c").read_text(encoding="utf8")
    start = machine.index("static int mt6768_mt6358_spk_amp_event(")
    event = machine[start:machine.index("static const struct snd_soc_dapm_widget mt6768_mt6358_widgets", start)]
    check('SND_SOC_DAPM_SPK(EXT_SPK_AMP_W_NAME, mt6768_mt6358_spk_amp_event)' in machine, "DAPM event")
    check("jd_p10_aw_event(event == SND_SOC_DAPM_POST_PMU)" in event, "machine dispatch")
    payload = profiles(acf, source)
    cc = os.environ.get("HOSTCC") or os.environ.get("CC") or "cc"
    compiler = [cc] if Path(cc).is_file() else shlex.split(cc)
    check(bool(compiler), "empty compiler")
    with tempfile.TemporaryDirectory(prefix="aw-pair-") as tmp:
        # Strip only the includes. Keep verify_acf, registration and the full
        # driver in the translation unit. No firmware bytes in the executable.
        (Path(tmp)/"aw-under-test.h").write_text(re.sub(r"^#include [^\n]+\n", "", source, flags=re.M),
                                                encoding="utf8")
        (Path(tmp)/"aw-event.h").write_text(event, encoding="utf8")
        (Path(tmp)/"host.c").write_bytes((HERE/"aw_pair_host.c").read_bytes())
        if Path(compiler[0]).name.lower() in ("cl.exe", "cl"):
            flags = ["/nologo", "/std:c11", "/W4", "/WX", "/wd4100", "host.c", "/Fetest.exe"]
        else:
            flags = ["-std=c11", "-Wall", "-Wextra", "-Wno-unused-parameter", "-Werror",
                     "host.c", "-o", "test.exe"]
        subprocess.run(compiler+flags, cwd=tmp, check=True)
        subprocess.run([str(Path(tmp)/"test.exe")], cwd=tmp, input=payload.hex().encode("ascii"), check=True)
    print("AW pair host tests:", "pinned A1901" if acf else "synthetic profiles", "fake crypto and bus")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("root", type=Path)
    parser.add_argument("acf", nargs="?", type=Path)
    main(**vars(parser.parse_args()))
