# Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.
"""Brings the models from Art/Frames into the plugin, and makes their materials.

UnrealEditor-Cmd HeyoteBBSSample.uproject -run=pythonscript -script=<this file> -AllowCommandletRendering
"""

import os

import unreal

SOURCE = os.path.join(unreal.SystemLibrary.get_project_directory(), "Art", "Frames")
TARGET = "/HeyoteBBS/Frames"
MESHES = ["SM_Terminal_Wall", "SM_Terminal_Desktop", "SM_Terminal_Pedestal", "SM_Tablet"]
# Color, metallic, roughness, glow.
MATERIALS = {
    "Metal": ((0.035, 0.040, 0.048), 1.0, 0.48, 0),
    "Panel": ((0.085, 0.095, 0.105), 1.0, 0.42, 0),
    "Edge": ((0.42, 0.40, 0.37), 1.0, 0.30, 0),
    "Accent": ((0.36, 0.17, 0.055), 1.0, 0.38, 0),
    "Dark": ((0.012, 0.013, 0.015), 0.0, 0.65, 0),
    "Glass": ((0.0, 0.0, 0.0), 0.0, 0.25, 0),
    "Glow": ((0.05, 0.75, 1.0), 0.0, 0.5, 2.2),
}
lib = unreal.MaterialEditingLibrary
assets = unreal.EditorAssetLibrary
tools = unreal.AssetToolsHelpers.get_asset_tools()


def get_or_make(name, cls, factory):
    path = f"{TARGET}/{name}"
    return unreal.load_asset(path) if assets.does_asset_exist(path) else tools.create_asset(name, TARGET, cls, factory)


def make_master():
    """
    One material, whose instances differ in their numbers. Noise makes the surface look used.

    The plugin's classes keep it loaded, and then Unreal can't clear it. To change its nodes, delete
    Content/Frames first.
    """
    if assets.does_asset_exist(f"{TARGET}/M_Frame"):
        return unreal.load_asset(f"{TARGET}/M_Frame")
    m = get_or_make("M_Frame", unreal.Material, unreal.MaterialFactoryNew())

    def node(cls, x, y, **values):
        e = lib.create_material_expression(m, cls, x, y)
        for key, value in values.items():
            e.set_editor_property(key, value)
        return e

    color = node(unreal.MaterialExpressionVectorParameter, -900, -200, parameter_name="Color", default_value=unreal.LinearColor(0.1, 0.1, 0.1))
    metallic = node(unreal.MaterialExpressionScalarParameter, -900, 50, parameter_name="Metallic", default_value=1.0)
    rough = node(unreal.MaterialExpressionScalarParameter, -900, 150, parameter_name="Roughness", default_value=0.5)
    glow = node(unreal.MaterialExpressionScalarParameter, -900, 450, parameter_name="Glow", default_value=0.0)
    where = node(unreal.MaterialExpressionLocalPosition, -1300, 250)
    noise = node(unreal.MaterialExpressionNoise, -1100, 250, scale=0.25, levels=3, output_min=0.75, output_max=1.3)
    wear = node(unreal.MaterialExpressionScalarParameter, -1100, 450, parameter_name="Wear", default_value=0.25)
    worn = node(unreal.MaterialExpressionLinearInterpolate, -700, 250, const_a=1.0)
    lib.connect_material_expressions(where, "", noise, "Position")
    lib.connect_material_expressions(noise, "", worn, "B")
    lib.connect_material_expressions(wear, "", worn, "Alpha")

    def times(a, b, x, y):
        e = node(unreal.MaterialExpressionMultiply, x, y)
        lib.connect_material_expressions(a, "", e, "A")
        lib.connect_material_expressions(b, "", e, "B")
        return e

    ok = lib.connect_material_property(times(color, worn, -500, -200), "", unreal.MaterialProperty.MP_BASE_COLOR)
    ok &= lib.connect_material_property(metallic, "", unreal.MaterialProperty.MP_METALLIC)
    ok &= lib.connect_material_property(times(rough, worn, -500, 150), "", unreal.MaterialProperty.MP_ROUGHNESS)
    ok &= lib.connect_material_property(times(color, glow, -500, 400), "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    assert ok
    lib.recompile_material(m)
    return m


master = make_master()
instances = {}
for name, (color, metallic, rough, glow) in MATERIALS.items():
    mi = get_or_make(f"MI_{name}", unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
    lib.set_material_instance_parent(mi, master)
    lib.set_material_instance_vector_parameter_value(mi, "Color", unreal.LinearColor(*color))
    lib.set_material_instance_scalar_parameter_value(mi, "Metallic", metallic)
    lib.set_material_instance_scalar_parameter_value(mi, "Roughness", rough)
    lib.set_material_instance_scalar_parameter_value(mi, "Glow", glow)
    lib.update_material_instance(mi)
    instances[name] = mi

for name in MESHES:
    options = unreal.FbxImportUI()
    options.import_mesh = True
    options.import_as_skeletal = False
    options.import_materials = False
    options.import_textures = False
    options.mesh_type_to_import = unreal.FBXImportType.FBXIT_STATIC_MESH
    data = options.static_mesh_import_data
    data.combine_meshes = True
    data.auto_generate_collision = False
    data.normal_import_method = unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS
    task = unreal.AssetImportTask()
    task.filename = os.path.join(SOURCE, name + ".fbx")
    task.destination_path = TARGET
    task.destination_name = name
    task.automated = task.replace_existing = True
    task.save = False
    task.options = options
    tools.import_asset_tasks([task])
    mesh = unreal.load_asset(f"{TARGET}/{name}")
    for i, slot in enumerate(mesh.static_materials):
        mesh.set_material(i, instances[str(slot.material_slot_name)])
    # One box is enough to walk into.
    box = mesh.get_bounding_box()
    size = box.max - box.min
    shape = unreal.KBoxElem()
    shape.set_editor_properties({"center": (box.min + box.max) / 2, "x": size.x, "y": size.y, "z": size.z})
    body = mesh.get_editor_property("body_setup")
    solid = unreal.KAggregateGeom()
    solid.set_editor_property("box_elems", [shape])
    body.set_editor_property("agg_geom", solid)
    unreal.log(f"FRAME {name}: {box.min} to {box.max}, {[str(s.material_slot_name) for s in mesh.static_materials]}, collisions {len(mesh.get_editor_property('body_setup').get_editor_property('agg_geom').get_editor_property('box_elems'))}")

assert assets.save_directory(TARGET, only_if_is_dirty=False)
for path in assets.list_assets(TARGET):
    unreal.log(f"FRAME asset {path}")
unreal.log("FRAMES SAVED")
