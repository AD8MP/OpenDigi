// The messages on F1 to F12, in four sets.
#pragma once
#include "store.h"
const int MACROS = 12;
struct Macro { Str label, text; };
inline const StrVec& BANKS() { static const StrVec v = {"Everyday", "Contest: run", "Contest: S&P", "PSK31"}; return v; }
inline const Macro& usual_macro(int bank, int i) {
    static const Macro M[4][MACROS] = {
        {{"CQ", "\\nCQ CQ CQ DE {MYCALL} {MYCALL} {MYCALL}\\nCQ CQ CQ DE {MYCALL} {MYCALL} {MYCALL} PSE K\\n"},
         {"Answer", "\\n{CALL} {CALL} DE {MYCALL} {MYCALL} KN\\n"},
         {"Report", "\\n{CALL} DE {MYCALL}\\nTNX FER CALL. UR RST {RST} {RST}\\nNAME {MYNAME} {MYNAME}\\nQTH {MYQTH} {MYQTH} GRID {GRID}\\nHW CPY? {CALL} DE {MYCALL} KN\\n"},
         {"Over", "\\nBTU {CALL} DE {MYCALL} KN\\n"},
         {"Station", "\\nRIG {RIG} PWR {POWER} W ANT {ANT}\\n"},
         {"73", "\\n{CALL} DE {MYCALL}\\nTNX FER QSO {NAME} 73 GL\\n{CALL} DE {MYCALL} SK\\n{LOG}"},
         {"QRZ?", "\\nQRZ? DE {MYCALL} {MYCALL} K\\n"}, {"Again?", "\\nPSE AGN AGN KN\\n"}, {"My call", " {MYCALL} {MYCALL} "}, {"His call", " {CALL} "},
         {"RY test", "\\nRYRYRYRYRYRYRYRY DE {MYCALL} {MYCALL}\\n"}, {"Quick fox", "\\nTHE QUICK BROWN FOX JUMPS OVER THE LAZY DOG 1234567890 DE {MYCALL}\\n"}},
        {{"CQ", "\\nCQ TEST {MYCALL} {MYCALL} CQ "}, {"Exchange", "\\n{CALL} {RST} {EXCH} {EXCH} {CALL} "}, {"TU, log", "\\n{CALL} TU {MYCALL} CQ {LOG}"},
         {"My call", "\\n{MYCALL} "}, {"His call", "\\n{CALL} "}, {"Again?", "\\n{CALL} AGN AGN "}, {"NR?", "\\nNR? NR? "}, {"QTH?", "\\nQTH? QTH? "},
         {"Exch only", "\\n{EXCH} {EXCH} "}, {"Dupe", "\\n{CALL} QSO B4 {MYCALL} CQ "}, {"Call?", "\\n{CALL}? "}, {"QRZ", "\\nQRZ {MYCALL} CQ "}},
        {{"My call", "\\n{MYCALL} {MYCALL} "}, {"Exchange", "\\n{CALL} TU {RST} {EXCH} {EXCH} "}, {"Exch, log", "\\nTU {RST} {EXCH} {EXCH} {LOG}"},
         {"Call once", "\\n{MYCALL} "}, {"His call", "\\n{CALL} "}, {"Again?", "\\nAGN AGN "}, {"NR?", "\\nNR? NR? "}, {"QTH?", "\\nQTH? QTH? "},
         {"Exch only", "\\n{EXCH} {EXCH} "}, {"Log", "{LOG}"}, {"R", "\\nR R "}, {"73", "\\nTU 73 "}},
        // small letters are shorter in PSK31, so they go faster and arrive better. Callsigns are in capital letters all the same
        {{"CQ", "\\nCQ CQ CQ de {MYCALL} {MYCALL} {MYCALL}\\nCQ CQ CQ de {MYCALL} {MYCALL} {MYCALL} pse k\\n"},
         {"Answer", "\\n{CALL} {CALL} de {MYCALL} {MYCALL} kn\\n"},
         {"Report", "\\n{CALL} de {MYCALL}\\nHello {NAME}, thanks for the call. Your RSQ is {RST} {RST}\\nName: {MYNAME} {MYNAME}\\nQTH: {MYQTH} {MYQTH}  Grid: {GRID}\\nHow copy? {CALL} de {MYCALL} kn\\n"},
         {"Over", "\\nbtu {CALL} de {MYCALL} kn\\n"},
         {"Station", "\\nRig: {RIG}, {POWER} W. Antenna: {ANT}\\n"},
         {"73", "\\n{CALL} de {MYCALL}\\nThanks for the QSO {NAME}, 73 and good DX\\n{CALL} de {MYCALL} sk\\n{LOG}"},
         {"QRZ?", "\\nQRZ? de {MYCALL} {MYCALL} k\\n"}, {"Again?", "\\npse repeat, kn\\n"}, {"My call", " {MYCALL} {MYCALL} "}, {"His call", " {CALL} "},
         {"Short rpt", "\\n{CALL} de {MYCALL} tnx, RSQ {RST} {RST} {MYSTATE} {MYSTATE} {CALL} de {MYCALL} kn\\n"}, {"Quick fox", "\\nthe quick brown fox jumps over the lazy dog 1234567890 de {MYCALL}\\n"}}};
    return M[bank][i];
}
inline Str macro_key(int bank, int i, const char* what) { return u::fmt("m%d_%d_%s", bank, i + 1, what); }
inline Macro macro(const Store& s, int bank, int i) {
    const Settings all = s.all();
    const Macro& d = usual_macro(bank, i);
    return {u::get(all, macro_key(bank, i, "label"), d.label), u::get(all, macro_key(bank, i, "text"), d.text)};
}
