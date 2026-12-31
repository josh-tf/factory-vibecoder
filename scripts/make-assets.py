"""Run inside the CSS Unreal Editor: imports the Vibe Terminal's and the Vibe Phone's models, materials and icons.

The building, its cost and its unlock are C++ (VibeTerminal.cpp), which loads these by name, so there is no Blueprint content: it is
available from the start and needs no research. The files, sizes and collision boxes come from scripts/make-models.py.
"""
import json
from pathlib import Path

import unreal

assets = Path(__file__).resolve().parents[1] / "assets"
built = json.loads((assets / "models.json").read_text())
tools = unreal.AssetToolsHelpers.get_asset_tools()
L = unreal.MaterialEditingLibrary


def save(asset):
    if not unreal.EditorAssetLibrary.save_loaded_asset(asset, False):
        raise RuntimeError("Could not save " + asset.get_name())
    return asset


def vanilla(path):
    asset = unreal.EditorAssetLibrary.load_asset("/Game/FactoryGame/" + path)
    if asset is None:
        raise RuntimeError("Missing game asset: " + path)
    return asset


def import_file(path, folder, options=None):
    task = unreal.AssetImportTask()
    task.filename, task.destination_path = str(assets / path), "/FactoryVibecoder/" + folder
    task.automated = task.replace_existing = True
    if options:
        task.options, task.factory = options, unreal.FbxFactory()
    tools.import_asset_tasks([task])
    asset = unreal.EditorAssetLibrary.load_asset("/FactoryVibecoder/%s/%s" % (folder, Path(path).stem))
    if asset is None:
        raise RuntimeError("Import failed: " + path)
    return asset


# The "light" slot: the game's Dimensional Depot material with our atlas (make-icon-atlas.py): plain colours and prints, and one cell
# that glows. On and Off differ in that cell and in how bright it is.
def part_texture(kind, compression=None, thing="Terminal"):
    texture = import_file("T_Vibe%sParts%s.png" % (thing, kind), "Models")
    if compression:
        texture.set_editor_property("srgb", False)
        texture.set_editor_property("compression_settings", compression)
    return save(texture)


light_parent = vanilla("Buildable/Factory/CentralStorage/Material/MI_CentralStorage_01")


def part_maps(thing):
    return {"ReflectionMap": part_texture("_Refl", unreal.TextureCompressionSettings.TC_MASKS, thing),
            "AOMasks": part_texture("_AOMasks", unreal.TextureCompressionSettings.TC_MASKS, thing),
            "Normal": part_texture("_N", unreal.TextureCompressionSettings.TC_NORMALMAP, thing)}


shared = part_maps("Terminal")


def light(name, colour):
    """Every inherited parameter is set on the instance itself: the build gun's materialise effect copies only an
    instance's own (as Hyperbelt's make-assets.py)."""
    material = tools.create_asset("MI_VibeTerminalLight" + name, "/FactoryVibecoder/Models", unreal.MaterialInstanceConstant,
                                  unreal.MaterialInstanceConstantFactoryNew())
    if material is None:
        raise RuntimeError("Could not create the light " + name)
    L.set_material_instance_parent(material, light_parent)
    for kind in ("texture", "scalar", "vector"):
        get = getattr(L, "get_material_instance_%s_parameter_value" % kind)
        put = getattr(L, "set_material_instance_%s_parameter_value" % kind)
        for parameter in getattr(L, "get_%s_parameter_names" % kind)(light_parent):
            put(material, parameter, get(material, parameter))
    for parameter, texture in {"Albedo": part_texture(name + "_BC"), **shared}.items():
        L.set_material_instance_texture_parameter_value(material, parameter, texture)
        if L.get_material_instance_texture_parameter_value(material, parameter) != texture:
            raise RuntimeError("The light %s did not take its %s" % (name, parameter))
    # At or below 1: brighter washes out. Off emits nothing.
    glow = unreal.LinearColor(*[(channel / 255) ** 2.2 if name == "On" else 0.0 for channel in colour], 1.0)
    L.set_material_instance_vector_parameter_value(material, "Emissive Color", glow)
    kept = L.get_material_instance_vector_parameter_value(material, "Emissive Color")
    if max(abs(kept.r - glow.r), abs(kept.g - glow.g), abs(kept.b - glow.b)) > .01:
        raise RuntimeError("The light %s did not take its colour" % name)
    L.update_material_instance(material)
    return save(material)


lights = {name: light(name, colour) for name, colour in built["lights"].items()}
# Off until the building says otherwise.
slots = {"factory": vanilla("-Shared/Material/MI_Factory_Base_01"), "light": lights["Off"]}

# The phone's (as Hypermonitors' handheld): children of the Object Scanner's. Each has a "1P" twin for the player who holds it: the game
# bends what is in the hand for the field of view, in the material. All its parts are in our atlas, as the factory material has no such twin.
scanner = {"": vanilla("Equipment/ObjectScanner/Material/MI_ObjectScanner_01"), "1P": vanilla("Equipment/ObjectScanner/Material/MI_ObjectScanner_01_1p")}
skin = {"Albedo": part_texture("_BC", None, "Phone"), **part_maps("Phone")}
app = import_file("T_VibePhoneScreen.png", "Models")
app.set_editor_property("never_stream", True)
save(app)
phone_glow = unreal.LinearColor(*[(channel / 255) ** 2.2 for channel in built["phone"]["light"]], 1.0)


def phone_light(view, parent):
    name = "MI_VibePhoneLight" + view
    material = tools.create_asset(name, "/FactoryVibecoder/Models", unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
    if material is None:
        raise RuntimeError("Could not create " + name)
    L.set_material_instance_parent(material, parent)
    for parameter, texture in skin.items():
        L.set_material_instance_texture_parameter_value(material, parameter, texture)
        if L.get_material_instance_texture_parameter_value(material, parameter) != texture:
            raise RuntimeError("%s did not take its %s" % (name, parameter))
    L.set_material_instance_vector_parameter_value(material, "Emissive Color", phone_glow)
    kept = L.get_material_instance_vector_parameter_value(material, "Emissive Color")
    if max(abs(kept.r - phone_glow.r), abs(kept.g - phone_glow.g), abs(kept.b - phone_glow.b)) > .01:
        raise RuntimeError("%s did not take its colour" % name)
    L.update_material_instance(material)
    return save(material)


def phone_screen(view):
    """The app, unlit. A live display takes its place through the SlateUI parameter, the name UWidgetComponent sets."""
    name = "MI_VibePhoneScreen" + view
    material = tools.create_asset(name, "/FactoryVibecoder/Models", unreal.Material, unreal.MaterialFactoryNew())
    if material is None:
        raise RuntimeError("Could not create " + name)
    material.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    picture = L.create_material_expression(material, unreal.MaterialExpressionTextureSampleParameter2D, -400, 0)
    picture.set_editor_property("parameter_name", "SlateUI")
    picture.set_editor_property("texture", app)
    wired = L.connect_material_property(picture, "RGB", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    if view:
        nothing = L.create_material_expression(material, unreal.MaterialExpressionGetMaterialAttributes, -1000, 400)
        bend = L.create_material_expression(material, unreal.MaterialExpressionMaterialFunctionCall, -700, 400)
        bend.set_editor_property("material_function", vanilla("PostProcess/MF_ApplyPaniniProjection"))
        wired = wired and L.connect_material_expressions(nothing, "", bend, "") and L.connect_material_property(bend, "", unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    if not wired:
        raise RuntimeError("%s could not be wired" % name)
    L.recompile_material(material)
    return save(material)


phone_lights = {view: phone_light(view, parent) for view, parent in scanner.items()}
phone_screens = {view: phone_screen(view) for view in scanner}
phone_slots = {"light": phone_lights[""], "screen": phone_screens[""]}

options = unreal.FbxImportUI()
options.import_mesh = True
options.import_as_skeletal = options.import_materials = options.import_textures = False
options.mesh_type_to_import = unreal.FBXImportType.FBXIT_STATIC_MESH
options.static_mesh_import_data.combine_meshes = True
options.static_mesh_import_data.auto_generate_collision = False
options.static_mesh_import_data.generate_lightmap_u_vs = False
options.static_mesh_import_data.normal_import_method = unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS
editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem) or unreal.new_object(unreal.StaticMeshEditorSubsystem)
SCREEN = [1.0, .25, .08]  # when each simpler model takes over: how much of the screen it fills (tools/blender-parts/lods.py)


def model(name, bounds, boxes, slots=slots, slack=2):
    """bounds and boxes are what make-models.py built, in the model's axes (assets/models.json). slack: cm the import may be off."""
    mesh = import_file("SM_Vibe%s.obj" % name, "Models", options)
    found = [str(slot.material_slot_name) for slot in mesh.static_materials]
    if sorted(found) != sorted(slots):
        raise RuntimeError("%s has the material slots %s" % (name, found))
    for index, slot in enumerate(found):
        mesh.set_material(index, slots[slot])
    box = mesh.get_bounding_box()
    for got, want in zip((box.min, box.max), bounds):
        if max(abs(a - b) for a, b in zip((got.x, got.y, got.z), want)) > slack:
            raise RuntimeError("%s was imported with the wrong size or axes: %s" % (name, box))
    for level in range(1, len(SCREEN)):  # our own, not Unreal's reducer, which bends plates and frames
        if editor.import_lod(mesh, level, str(assets / "lods" / ("SM_Vibe%s_LOD%d.obj" % (name, level)))) != level:
            raise RuntimeError("Could not import LOD %d of %s" % (level, name))
        for section in range(mesh.get_num_sections(level)):
            if editor.get_lod_material_slot(mesh, level, section) >= len(found):
                raise RuntimeError("LOD %d of %s has a material of its own" % (level, name))
    if not editor.set_lod_screen_sizes(mesh, SCREEN):
        raise RuntimeError("Could not set when the LODs of %s show" % name)
    # Boxes, for the build gun, the Use key and the player to hit.
    editor.remove_collisions(mesh)
    geometry = unreal.KAggregateGeom()
    elements = []
    for centre, size in boxes:
        element = unreal.KBoxElem()
        element.set_editor_property("center", unreal.Vector(*centre))
        for axis, length in zip(("x", "y", "z"), size):
            element.set_editor_property(axis, length)
        elements.append(element)
    geometry.set_editor_property("box_elems", elements)
    mesh.get_editor_property("body_setup").set_editor_property("agg_geom", geometry)
    if editor.get_simple_collision_count(mesh) != len(boxes):
        raise RuntimeError("%s did not keep its collision boxes" % name)
    save(mesh)


for name, about in built["models"].items():
    model(name, about["bounds"], about["boxes"])
model("Phone", built["phone"]["bounds"], built["phone"]["boxes"], phone_slots, .05)

for name in ("Terminal_256", "Terminal_512", "Phone_256", "Phone_512"):
    icon = import_file("icons/T_Vibe%s.png" % name, "Icons")
    icon.set_editor_property("lod_group", unreal.TextureGroup.TEXTUREGROUP_UI)
    icon.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_EDITOR_ICON)
    # Mips, as the game's own icons have: the build menu draws them at about 85 px, and without mips they look jagged.
    icon.set_editor_property("mip_gen_settings", unreal.TextureMipGenSettings.TMGS_SIMPLE_AVERAGE)
    icon.set_editor_property("never_stream", True)
    save(icon)
unreal.log("Factory Vibecoder: models, materials and icons created")
