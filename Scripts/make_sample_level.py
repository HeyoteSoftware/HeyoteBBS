# Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.
"""Makes the sample level again from nothing: Content/Maps/Station.umap.

UnrealEditor-Cmd HeyoteBBSSample.uproject -run=pythonscript -script=<this file>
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

# A hall, 24 m by 16 m, open to the sky, with a wall across part of the middle.
box("Floor", 0, 0, -10, 2400, 1600, 20)
box("Wall north", 1210, 0, 150, 20, 1600, 300)
box("Wall south", -1210, 0, 150, 20, 1600, 300)
box("Wall east", 0, 810, 150, 2400, 20, 300)
box("Wall west", 0, -810, 150, 2400, 20, 300)
box("Divider", 0, 450, 150, 20, 700, 300)
box("Table", 0, -250, 40, 120, 260, 80)

# Terminals face +X.
device(unreal.BbsTerminal, "Dock terminal", -1150, -300, 85)
device(unreal.BbsTerminal, "Lounge terminal", 1150, 300, 85, yaw=180)
# These start on a tribe's own board, once it has one.
device(unreal.BbsTerminal, "Wolves terminal", -1150, 300, 85, group_id="Wolves")
device(unreal.BbsTerminal, "Foxes terminal", 1150, -300, 85, yaw=180, group_id="Foxes")
# This one has the boards but no private mail.
device(unreal.BbsTerminal, "Public kiosk", 0, -770, 85, yaw=90, has_mail=False, has_network=False, board_tags=["general", "trade"])
device(unreal.BbsTablet, "Tablet A", -20, -330, 84, yaw=180, pitch=90)
device(unreal.BbsTablet, "Tablet B", -20, -170, 84, yaw=180, pitch=90)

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
