"""kc_boards.py: the boards an image can be for, by the UF2 family in its header and in the link's INFO (family=),
as src/board_id.h and web/src/kc-boards.mjs have them.
"""

KCUSB = 0xEA6C72DB

BOARDS = {KCUSB: "KC-USB"}

def name(family):
    """What a board is called, or the family in hex for one no board has."""
    return BOARDS.get(family, "UF2 family %08X" % family)
