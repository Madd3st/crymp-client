"""Read the real compilation units, including from pre-split git revisions."""
from pathlib import Path

MODULES = ('BotBrainNavigation.cpp', 'BotBrainPowerStruggle.cpp', 'BotBrainEquipment.cpp', 'BotBrainRoam.cpp', 'BotBrainCombat.cpp', 'BotBrainRecovery.cpp', 'BotBrainTraversal.cpp', 'BotBrainControl.cpp', 'BotBrainHqTank.cpp')


def brain_source(read):
    root = 'Code/CryGame/Bots/'
    main = read(root + 'BotBrain.cpp')
    if 'BotBrainInternal.h' not in main:
        return main
    return '\n'.join([read(root + 'BotBrainInternal.h'), main] +
                     [read(root + name) for name in MODULES if name != 'BotBrainHqTank.cpp' or 'UpdateHqTank(' in main])


def local_brain(file):
    file = Path(file)
    return brain_source(lambda path: (file.parent / Path(path).name).read_text(encoding='utf-8-sig'))
