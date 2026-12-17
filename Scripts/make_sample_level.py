# Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.
"""Makes the sample level again from nothing: Content/Maps/Station.umap.

UnrealEditor-Cmd HeyoteBBSSample.uproject -run=pythonscript -script=<this file> -AllowCommandletRendering
"""

import unreal

LEVEL = "/Game/Maps/Station"
CUBE = unreal.load_asset("/Engine/BasicShapes/Cube")
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)


def spawn(cls, label, x, y, z, yaw=0.0, pitch=0.0):
    actor = actors.spawn_actor_from_class(cls, unreal.Vector(x, y, z), unreal.Rotator(roll=0, pitch=pitch, yaw=yaw))
    actor.set_actor_label(label)
    return actor


def box(label, x, y, z, sx, sy, sz):
    """A box with its center at x, y, z and its size in cm."""
    actor = spawn(unreal.StaticMeshActor, label, x, y, z)
    actor.static_mesh_component.set_static_mesh(CUBE)
    actor.set_actor_scale3d(unreal.Vector(sx / 100, sy / 100, sz / 100))
    return actor


def device(cls, name, x, y, z, yaw=0.0, pitch=0.0, **properties):
    actor = spawn(cls, name, x, y, z, yaw, pitch)
    actor.set_editor_property("device_name", name)
    for key, value in properties.items():
        actor.set_editor_property(key, value)


if unreal.EditorAssetLibrary.does_asset_exist(LEVEL):
    # The level may be open already, and then it can't be replaced.
    assert levels.load_level(LEVEL)
    for old in actors.get_all_level_actors():
        actors.destroy_actor(old)
else:
    assert levels.new_level(LEVEL)

def window_glass():
    """Clear glass, made once."""
    path = "/Game/Maps/M_Window"
    if unreal.EditorAssetLibrary.does_asset_exist(path):
        return unreal.load_asset(path)
    lib = unreal.MaterialEditingLibrary
    m = unreal.AssetToolsHelpers.get_asset_tools().create_asset("M_Window", "/Game/Maps", unreal.Material, unreal.MaterialFactoryNew())
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    for prop, value in ((unreal.MaterialProperty.MP_OPACITY, 0.12), (unreal.MaterialProperty.MP_ROUGHNESS, 0.1)):
        e = lib.create_material_expression(m, unreal.MaterialExpressionConstant, -300, 0)
        e.set_editor_property("r", value)
        assert lib.connect_material_property(e, "", prop)
    color = lib.create_material_expression(m, unreal.MaterialExpressionConstant3Vector, -300, 200)
    color.set_editor_property("constant", unreal.LinearColor(0.5, 0.7, 0.75))
    assert lib.connect_material_property(color, "", unreal.MaterialProperty.MP_BASE_COLOR)
    lib.recompile_material(m)
    assert unreal.EditorAssetLibrary.save_asset(path)
    return m


# A hall, 24 m by 16 m, open to the sky, with a wall across part of the middle.
box("Floor", 0, 0, -10, 2400, 1600, 20)
box("Wall north", 1210, 0, 150, 20, 1600, 300)
box("Wall south", -1210, 0, 150, 20, 1600, 300)
box("Wall east", 0, 810, 150, 2400, 20, 300)
box("Wall west", 0, -810, 150, 2400, 20, 300)
# The divider has a window in it.
box("Divider 1", 0, 200, 150, 20, 200, 300)
box("Divider 2", 0, 700, 150, 20, 200, 300)
box("Divider below", 0, 450, 35, 20, 300, 70)
box("Divider above", 0, 450, 260, 20, 300, 80)
box("Window", 0, 450, 145, 2, 300, 150).static_mesh_component.set_material(0, window_glass())
box("Table", 0, -250, 40, 120, 260, 80)

# Terminals face +X.
WALL, DESKTOP, PEDESTAL = unreal.BbsTerminalForm.WALL_MOUNT, unreal.BbsTerminalForm.DESKTOP, unreal.BbsTerminalForm.PEDESTAL
device(unreal.BbsTerminal, "Dock terminal", -1200, -300, 140, form=WALL)
box("Lounge desk", 1150, 300, 37, 90, 180, 74)
device(unreal.BbsTerminal, "Lounge terminal", 1140, 300, 74, yaw=180, form=DESKTOP)
device(unreal.BbsTerminal, "Window terminal", 1, 450, 140, form=WALL)
# These start on a tribe's own board, once it has one.
device(unreal.BbsTerminal, "Wolves terminal", -1120, 300, 0, group_id="Wolves", form=PEDESTAL)
device(unreal.BbsTerminal, "Foxes terminal", 1120, -300, 0, yaw=180, group_id="Foxes", form=PEDESTAL)
# This one has the boards but no private mail.
device(unreal.BbsTerminal, "Public kiosk", 0, -730, 0, yaw=90, form=PEDESTAL, has_mail=False, has_network=False, board_tags=["general", "trade"])
device(unreal.BbsTablet, "Tablet A", -20, -330, 82, yaw=180, pitch=90)
device(unreal.BbsTablet, "Tablet B", -20, -170, 82, yaw=180, pitch=90)

for i, (x, y, yaw) in enumerate([(-600, -300, 0), (-600, -100, 0), (600, 300, 0), (600, -300, 180), (-600, 300, 0), (600, 0, 180)]):
    spawn(unreal.PlayerStart, f"PlayerStart{i}", x, y, 100, yaw)

sun = spawn(unreal.DirectionalLight, "Sun", 0, 0, 1000, yaw=40, pitch=-50)
sun.light_component.set_mobility(unreal.ComponentMobility.MOVABLE)
sun.light_component.set_editor_property("intensity", 5.0)
sun.light_component.set_editor_property("atmosphere_sun_light", True)
spawn(unreal.SkyAtmosphere, "Sky", 0, 0, 0)
sky = spawn(unreal.SkyLight, "SkyLight", 0, 0, 500)
sky.light_component.set_mobility(unreal.ComponentMobility.MOVABLE)
sky.light_component.set_editor_property("real_time_capture", True)
sky.light_component.set_editor_property("intensity", 4.0)

assert levels.save_current_level()
unreal.log("SAMPLE LEVEL SAVED")
