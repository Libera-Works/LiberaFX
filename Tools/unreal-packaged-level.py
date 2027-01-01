"""Runs inside Unreal (Tools/Check-UnrealPackagedGame.py): imports the effects and saves a level with a camera that sees each of them in
a cell of its own. The argument is a JSON file: folder (in the content), level, camera (distance in cm, field of view), effects, and a
material to make that only an effect names."""
import json
import sys

import unreal

with open(sys.argv[1], encoding="utf-8") as file:
    plan = json.load(file)
world = unreal.EditorLoadingAndSavingUtils.new_blank_map(False)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
tools = unreal.AssetToolsHelpers.get_asset_tools()

camera = actors.spawn_actor_from_class(unreal.CameraActor, unreal.Vector(-plan["distance"], 0, 0))
camera.set_editor_property("auto_activate_for_player", unreal.AutoReceiveInput.PLAYER0)
camera.camera_component.set_editor_property("field_of_view", plan["fieldOfView"])
camera.camera_component.set_editor_property("constrain_aspect_ratio", False)
actors.spawn_actor_from_class(unreal.PlayerStart, unreal.Vector(-3 * plan["distance"], 0, 0))  # the player has a body: behind the camera
light = actors.spawn_actor_from_class(unreal.DirectionalLight, unreal.Vector(-500, 0, 800), unreal.Rotator(roll=0, pitch=-35, yaw=20))
light.light_component.set_editor_property("intensity", 3.0)

folder, name = plan["material"].rsplit("/", 1)
material = tools.create_asset(name, folder, unreal.Material, unreal.MaterialFactoryNew())
material.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
material.set_editor_property("used_with_instanced_static_meshes", True)
colour = unreal.MaterialEditingLibrary.create_material_expression(material, unreal.MaterialExpressionConstant3Vector)
colour.set_editor_property("constant", unreal.LinearColor(0.02, 0.3, 0.05, 1.0))
unreal.MaterialEditingLibrary.connect_material_property(colour, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
if not unreal.EditorAssetLibrary.save_loaded_asset(material, only_if_is_dirty=False):
    raise SystemExit(f"LEVEL FAILED: {plan['material']} cannot be saved")

imported = {}
for effect in plan["effects"]:
    asset = imported.get(effect["name"])
    if not asset:
        task = unreal.AssetImportTask()
        for name, value in (("filename", effect["package"]), ("destination_path", plan["folder"]), ("destination_name", effect["name"]),
                            ("automated", True), ("replace_existing", True), ("save", True)):
            task.set_editor_property(name, value)
        tools.import_asset_tasks([task])
        paths = list(task.get_editor_property("imported_object_paths"))
        asset = imported[effect["name"]] = unreal.load_asset(paths[0]) if paths else None
    place = unreal.Vector(effect["x"], effect["y"], effect["z"])
    if not asset:
        raise SystemExit(f"LEVEL FAILED: {effect['name']} was not imported")
    # By class: a commandlet has no actor factories, which place an asset in the editor.
    actor = actors.spawn_actor_from_class(unreal.LiberaEffectActor, place)
    actor.get_editor_property("effect_component").set_editor_property("package", asset)
    for bar in range(7 if effect["bars"] else 0):  # something to see through a distortion
        behind = actors.spawn_actor_from_class(unreal.StaticMeshActor, place + unreal.Vector(200, 55 * (bar - 3), 100))
        behind.set_actor_scale3d(unreal.Vector(0.1, 0.25, 3))
        behind.static_mesh_component.set_static_mesh(unreal.load_asset("/Engine/BasicShapes/Cube"))

# A level may have the component for the live preview, which a shipping game cannot do: it must load all the same (#574).
subobjects = unreal.get_engine_subsystem(unreal.SubobjectDataSubsystem)
made, why = subobjects.add_new_subobject(unreal.AddNewSubobjectParams(parent_handle=subobjects.k2_gather_subobject_data_for_instance(actor)[0],
                                                                     new_class=unreal.LiberaEditorConnectionComponent))
connection = actor.get_component_by_class(unreal.LiberaEditorConnectionComponent)
if not connection:
    raise SystemExit(f"LEVEL FAILED: no component for the live preview: {why}")
connection.set_editor_property("auto_connect", True)

# So may a Blueprint have the component for the live game. Its settings are saved in it.
factory = unreal.BlueprintFactory()
factory.set_editor_property("parent_class", unreal.Actor)
blueprint = tools.create_asset("BP_LiveGame", plan["folder"], None, factory)
made, why = subobjects.add_new_subobject(unreal.AddNewSubobjectParams(parent_handle=subobjects.k2_gather_subobject_data_for_blueprint(blueprint)[0],
                                                                     new_class=unreal.LiberaLiveGameEndpointComponent, blueprint_context=blueprint))
library = unreal.SubobjectDataBlueprintFunctionLibrary
endpoint = library.get_object(library.get_data(made))
if not isinstance(endpoint, unreal.LiberaLiveGameEndpointComponent):
    raise SystemExit(f"LEVEL FAILED: the Blueprint has no component for the live game: {why}")
endpoint.set_editor_property("development_opt_in", True)
unreal.BlueprintEditorLibrary.compile_blueprint(blueprint)
actors.spawn_actor_from_class(blueprint.generated_class(), unreal.Vector(0, 0, 0))

if not unreal.EditorLoadingAndSavingUtils.save_map(world, plan["level"]):
    raise SystemExit(f"LEVEL FAILED: {plan['level']} cannot be saved")
unreal.EditorAssetLibrary.save_directory(plan["folder"], only_if_is_dirty=False)
