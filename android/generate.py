#!/usr/bin/env python3
"""Génère le projet Android de MyBand (Gradle / Android Studio) avec le Projucer de JUCE.

Le CMake de JUCE ne sait pas produire d'application Android : ce script écrit un fichier
MyBand.jucer (liste des sources de Source/, modules JUCE, réglages Android), puis demande
au Projucer d'en tirer le projet Gradle dans android/Builds/Android.

    python3 android/generate.py --projucer <chemin du Projucer> [--version-code N]

Signature de l'APK (facultatif) : variables d'environnement MYBAND_KEYSTORE (chemin),
MYBAND_KEYSTORE_PASSWORD, MYBAND_KEY_ALIAS, MYBAND_KEY_PASSWORD. Sans elles, l'APK est
signé avec la clé de débogage d'Android (~/.android/debug.keystore).
"""

import argparse
import hashlib
import os
import re
import subprocess
import sys
from pathlib import Path
from xml.sax.saxutils import quoteattr

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent

MODULES = [
    "juce_core", "juce_events", "juce_data_structures", "juce_graphics", "juce_gui_basics",
    "juce_gui_extra", "juce_audio_basics", "juce_audio_devices", "juce_audio_formats",
    "juce_audio_processors", "juce_audio_utils",
]

# Réglages des modules (AppConfig) : pas de plugins tiers ni de navigateur intégré sur Android
JUCE_OPTIONS = {
    "JUCE_PLUGINHOST_VST3": "0",
    "JUCE_PLUGINHOST_VST": "0",
    "JUCE_PLUGINHOST_AU": "0",
    "JUCE_PLUGINHOST_LV2": "0",
    "JUCE_PLUGINHOST_LADSPA": "0",
    "JUCE_WEB_BROWSER": "0",
    "JUCE_USE_CURL": "0",
    "JUCE_USE_MP3AUDIOFORMAT": "1",
    "JUCE_USE_ANDROID_OBOE": "1",
}


def file_id(path: str) -> str:
    """Identifiant stable (le Projucer en veut un par fichier)."""
    return hashlib.sha1(path.encode()).hexdigest()[:6]


def project_version() -> str:
    m = re.search(r"project\(MyBand VERSION ([0-9.]+)", (ROOT / "CMakeLists.txt").read_text())
    return m.group(1) if m else "0.1.0"


def source_group(folder: Path, indent: str) -> str:
    """Groupe du Projucer pour un dossier de Source/ (récursif)."""
    out = []
    for p in sorted(folder.iterdir()):
        rel = os.path.relpath(p, HERE)
        if p.is_dir():
            out.append(f'{indent}<GROUP id="{{{file_id(rel)}}}" name={quoteattr(p.name)}>')
            out.append(source_group(p, indent + "  "))
            out.append(f"{indent}</GROUP>")
        elif p.suffix in (".cpp", ".h"):
            compile_ = "1" if p.suffix == ".cpp" else "0"
            out.append(f'{indent}<FILE id="{file_id(rel)}" name={quoteattr(p.name)} compile="{compile_}" '
                       f'resource="0" file={quoteattr(rel)}/>')
    return "\n".join(out)


def signing_attributes() -> str:
    keystore = os.environ.get("MYBAND_KEYSTORE")
    if not keystore:
        return ""
    values = {
        "androidKeyStore": str(Path(keystore).resolve()),
        "androidKeyStorePass": os.environ.get("MYBAND_KEYSTORE_PASSWORD", ""),
        "androidKeyAlias": os.environ.get("MYBAND_KEY_ALIAS", "myband"),
        "androidKeyAliasPass": os.environ.get("MYBAND_KEY_PASSWORD", os.environ.get("MYBAND_KEYSTORE_PASSWORD", "")),
    }
    return " ".join(f"{k}={quoteattr(v)}" for k, v in values.items())


def make_jucer(version_code: int) -> str:
    modules_path = os.path.relpath(ROOT / "libs" / "JUCE" / "modules", HERE)
    modules = "\n".join(f'    <MODULE id="{m}" showAllCode="1" useLocalCopy="0" useGlobalPath="0"/>' for m in MODULES)
    module_paths = "\n".join(f'        <MODULEPATH id="{m}" path={quoteattr(modules_path)}/>' for m in MODULES)
    options = " ".join(f'{k}="{v}"' for k, v in JUCE_OPTIONS.items())

    return f"""<?xml version="1.0" encoding="UTF-8"?>

<JUCERPROJECT id="MyBnd1" name="MyBand" projectType="guiapp" version="{project_version()}"
              bundleIdentifier="org.myband.daw" companyName="MyBand Project"
              displaySplashScreen="0" cppLanguageStandard="17" useAppConfig="1"
              addUsingNamespaceToJuceHeader="1" jucerFormatVersion="1">
  <MAINGROUP id="MyBndG" name="MyBand">
    <GROUP id="{{{file_id('Source')}}}" name="Source">
{source_group(ROOT / "Source", "      ")}
    </GROUP>
  </MAINGROUP>
  <EXPORTFORMATS>
    <ANDROIDSTUDIO targetFolder="Builds/Android" androidMinimumSDK="26" androidVersionCode="{version_code}"
                   androidScreenOrientation="landscape" microphonePermissionNeeded="1"
                   androidEnableContentSharing="1" androidReadMediaAudioPermission="1"
                   androidBluetoothScanNeeded="1" androidBluetoothConnectNeeded="1" {signing_attributes()}>
      <CONFIGURATIONS>
        <CONFIGURATION isDebug="1" name="Debug" androidArchitectures="arm64-v8a" headerPath="../../../Source"/>
        <CONFIGURATION isDebug="0" name="Release" androidArchitectures="arm64-v8a" optimisation="3" headerPath="../../../Source"/>
      </CONFIGURATIONS>
      <MODULEPATHS>
{module_paths}
      </MODULEPATHS>
    </ANDROIDSTUDIO>
  </EXPORTFORMATS>
  <MODULES>
{modules}
  </MODULES>
  <JUCEOPTIONS {options}/>
</JUCERPROJECT>
"""


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--projucer", required=True, help="exécutable du Projucer")
    parser.add_argument("--version-code", type=int, default=1, help="numéro de version Android (croissant)")
    args = parser.parse_args()

    jucer = HERE / "MyBand.jucer"
    jucer.write_text(make_jucer(args.version_code), encoding="utf-8")
    print(f"Écrit : {jucer}")

    result = subprocess.run([args.projucer, "--resave", str(jucer)])
    if result.returncode != 0:
        print("Échec du Projucer", file=sys.stderr)
        return result.returncode

    print(f"Projet Android : {HERE / 'Builds' / 'Android'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
