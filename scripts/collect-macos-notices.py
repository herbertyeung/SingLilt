#!/usr/bin/env python3
"""Collect actual native dependency versions, formula recipes and SBOMs."""
from pathlib import Path
import json
import shutil
import subprocess
import sys
bundle=Path(sys.argv[1]).resolve()
prefix = Path(subprocess.check_output(["brew", "--prefix"], text=True).strip())
cellar = Path(subprocess.check_output(["brew", "--cellar"], text=True).strip()).resolve()
installed = {}
frameworks = bundle / "Contents/Frameworks"
plugins = bundle / "Contents/PlugIns"
libraries = [p for p in frameworks.iterdir() if p.suffix in (".framework", ".dylib")]
libraries.extend(plugins.rglob("*.dylib"))
# Homebrew keeps keg-only libraries and Qt plugins outside the linked lib directory.
kegs = [path for path in cellar.glob("*/*") if path.is_dir()]
for item in libraries:
    if item.is_relative_to(plugins):
        relative = item.relative_to(plugins)
        candidates = [Path(base) / relative for base in ("share/qt/plugins", "lib/qt/plugins", "plugins")]
    else:
        candidates = [Path("lib") / item.name]
    linked = [prefix / path for path in candidates if (prefix / path).exists()]
    matches = linked or [keg / path for keg in kegs for path in candidates if (keg / path).exists()]
    if not matches:
        matches = [path for path in cellar.rglob(item.name) if path.exists()]
    roots = set()
    for source in matches:
        resolved = source.resolve()
        if resolved.is_relative_to(cellar):
            formula, version = resolved.relative_to(cellar).parts[:2]
            roots.add(cellar / formula / version)
    if len(roots) != 1:
        raise RuntimeError(f"Cannot uniquely identify Homebrew origin for {item}: {roots}")
    root = roots.pop()
    formula = root.parent.name
    if formula in installed and installed[formula] != root:
        raise RuntimeError(f"Multiple versions of {formula} in bundle")
    installed[formula] = root
notices=bundle/'Contents/Resources/licenses/macos-runtime'
notices.mkdir(parents=True,exist_ok=True)
records=[]
for formula,root in sorted(installed.items()):
    dest=notices/formula
    dest.mkdir(exist_ok=True)
    for name in ('INSTALL_RECEIPT.json','sbom.spdx.json'):
        if (root/name).is_file():shutil.copy2(root/name,dest/name)
    for recipe in (root/'.brew').glob('*.rb'):shutil.copy2(recipe,dest/recipe.name)
    for sbom in (root/'share/qt/sbom').glob('*.spdx'):shutil.copy2(sbom,dest/sbom.name)
    for name in ('LICENSE','LICENSE.txt','COPYING','COPYING.LIB'):
        if (root/name).is_file():shutil.copy2(root/name,dest/name)
    records.append({'formula':formula,'version':root.name,'buildRecipe':f'https://github.com/Homebrew/homebrew-core','sourceAndLicenseInformation':'See included formula recipe and SBOM for exact upstream source and licence.'})
(notices/'DEPENDENCIES.json').write_text(json.dumps(records,indent=2)+'\n')
print('Recorded native dependency provenance:',len(records))
