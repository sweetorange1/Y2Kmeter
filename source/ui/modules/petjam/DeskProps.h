// Included inside RoomPlay::paint's switch. Everything is drawn behind
// the sprite on its 1x grid and within the local repaint rectangle.
        case Play::metronome:
        case Play::record:
            #include "Devices16Studio.h"
            break;
        case Play::fan:
        {
            #include "MachineProps.h"
            break;
        }
        case Play::gadget:
            #include "Devices16Utility.h"
            break;
        case Play::tape:
            #include "Devices16Deck.h"
            break;
        case Play::stamp:
            #include "CardShowProps.h"
            break;
        case Play::orbit: case Play::prism:
            #include "Visual16Show.h"
