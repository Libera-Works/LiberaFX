"""Runs inside Unreal (Tools/Write-UnrealClipSample.py): imports the figure of the samples (Humanoid.glb), as the import dialog
does, and gives its assets the names that the sample's commandlet looks for. Arguments: the file, the folder in the content."""
import sys

import unreal

SHOWN = ("Walk", "Idle", "SwordCombo")  # the movements of the show; the others stay out of the plugin

file, folder = sys.argv[1], sys.argv[2].rstrip("/")
pipeline = unreal.InterchangeGenericAssetsPipeline()
pipeline.common_meshes_properties.set_editor_property("bake_meshes", False)  # the sword stays in the space of the hand's bone
pipeline.common_meshes_properties.set_editor_property("convert_statics_in_bone_hierarchy_to_skeletals", False)
pipeline.mesh_pipeline.set_editor_property("build_nanite", False)
pipeline.mesh_pipeline.set_editor_property("collision", False)
pipeline.mesh_pipeline.set_editor_property("create_physics_asset", False)
pipeline.animation_pipeline.set_editor_property("custom_bone_animation_sample_rate", 60)  # every frame: the blade is fast
pipeline.animation_pipeline.set_editor_property("import_custom_attribute", False)
pipeline.material_pipeline.set_editor_property("import_materials", False)
pipeline.material_pipeline.texture_pipeline.set_editor_property("import_textures", False)
parameters = unreal.ImportAssetParameters()
parameters.set_editor_property("is_automated", True)
parameters.set_editor_property("override_pipelines", [unreal.SoftObjectPath(pipeline.get_path_name())])
unreal.InterchangeManager.get_interchange_manager_scripted().import_asset(folder, unreal.InterchangeManager.create_source_data(file), parameters)

library = unreal.EditorAssetLibrary
for path in library.list_assets(folder, recursive=True):
    asset = library.load_asset(path)
    kind, name = asset.get_class().get_name(), asset.get_name()
    if kind == "AnimSequence":
        clip = next((clip for clip in SHOWN if name.endswith(clip)), None)
        wanted = clip and "AS_" + clip
    else:
        wanted = {"SkeletalMesh": "SK_Humanoid", "Skeleton": "SKEL_Humanoid", "StaticMesh": "SM_Sword"}.get(kind)
    print(f"IMPORTED {kind} {path} -> {wanted}")
    if not wanted:
        library.delete_asset(path)
    elif not library.rename_asset(path, f"{folder}/{wanted}"):
        raise SystemExit(f"{path} cannot be renamed")
library.save_directory(folder, only_if_is_dirty=False)
print("IMPORTED ALL")
