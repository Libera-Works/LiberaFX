"""Runs inside Unreal (Tools/Check-UnrealPackagedSlots.py): imports a project.lfxsettings. The argument is a JSON file: file, folder, name."""
import json
import sys

import unreal

with open(sys.argv[1], encoding="utf-8") as file:
    plan = json.load(file)
task = unreal.AssetImportTask()
for name, value in (("filename", plan["file"]), ("destination_path", plan["folder"]), ("destination_name", plan["name"]),
                    ("automated", True), ("replace_existing", True), ("save", True)):
    task.set_editor_property(name, value)
unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
if not task.get_editor_property("imported_object_paths"):
    raise SystemExit(f"IMPORT FAILED: {plan['file']}")
