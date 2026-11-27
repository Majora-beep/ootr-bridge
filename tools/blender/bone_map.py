"""OoT remake (Switch 2) Link skeleton -> Skyrim character skeleton (PyNifly bone names).

Every Link bone that isn't listed here is merged into its nearest listed ancestor,
so face, hair, ear, eye and Ph_* cloth/physics bones follow the bone they hang from.
"""

SIDES = (('_L', '.L'), ('_R', '.R'))

CORE = {
    'Root': 'NPC Root',
    'Skl_Root': 'NPC Pelvis',
    'Waist': 'NPC Pelvis',
    'Spine_1': 'NPC Spine',
    'Spine_2': 'NPC Spine2',   # Skyrim has Spine1 between; weights get split later
    'Neck': 'NPC Neck',
    'Head': 'NPC Head',
}

PER_SIDE = {
    'Clavicle': 'NPC Clavicle',
    'Arm_1': 'NPC UpperArm',
    'Arm_2': 'NPC Forearm',
    'Wrist': 'NPC Hand',
    'Weapon': 'NPC Hand',
    'Wrist_Finger_B': 'NPC Hand',
    'Wrist_Finger_C': 'NPC Hand',
    'Wrist_Finger_D': 'NPC Hand',
    'Wrist_Finger_E': 'NPC Hand',
    'Leg_1': 'NPC Thigh',
    'Leg_2': 'NPC Calf',
    'Ankle': 'NPC Foot',
    'Toe': 'NPC Toe0',
}
# OoT fingers A..E are thumb..little finger; Skyrim Finger0x..4x, three joints each.
for i, letter in enumerate('ABCDE'):
    for j in range(3):
        PER_SIDE[f'Finger_{letter}_{j + 1}'] = f'NPC Finger{i}{j}'


def build_map():
    m = dict(CORE)
    for oot, sky in PER_SIDE.items():
        for os_, ss in SIDES:
            m[oot + os_] = sky + ss
    return m


BONE_MAP = build_map()

# Joints whose positions the fit lines up, as (OoT bone, Skyrim bone) chains per limb.
FIT_CHAINS = []
for os_, ss in SIDES:
    FIT_CHAINS += [
        [('Clavicle' + os_, 'NPC Clavicle' + ss), ('Arm_1' + os_, 'NPC UpperArm' + ss),
         ('Arm_2' + os_, 'NPC Forearm' + ss), ('Wrist' + os_, 'NPC Hand' + ss)],
        [('Leg_1' + os_, 'NPC Thigh' + ss), ('Leg_2' + os_, 'NPC Calf' + ss),
         ('Ankle' + os_, 'NPC Foot' + ss), ('Toe' + os_, 'NPC Toe0' + ss)],
    ]
FIT_CHAINS.append([('Skl_Root', 'NPC Pelvis'), ('Spine_1', 'NPC Spine'), ('Spine_2', 'NPC Spine2'),
                   ('Neck', 'NPC Neck'), ('Head', 'NPC Head')])
