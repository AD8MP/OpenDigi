// The contests OpenRTTY knows: what is sent, what is copied, and which log of OpenLogBook the contacts belong in.
#pragma once
#include "shared/util.h"

struct Contest {
    Str key, title;
    Str id;                       // ADIF CONTEST_ID and Cabrillo CONTEST
    bool rst, nr, name, qth, zone, text;     // what the other station sends
    enum Sends { NONE, QTH_OR_NR, NAME_QTH, ZONE_QTH, NR, TEXT } sends;
    StrVec bands;
    Str olb;                      // a contest module of OpenLogBook: the beginning of its log's name. "": the contacts go to the main log
};
const std::vector<Contest>& contests();                 // the first is "no contest"
const Contest& contest_by_key(const Str& key);
Str contest_log(const Contest& c, int64_t now);         // the log its module in OpenLogBook uses at this time: RTTYRU-2027
bool is_place(const Str& s);                            // a state or a province as it is sent in contests
Str place_as_logged(const Contest& c, const Str& typed);   // PEI is PE; in the Roundup NL is NF
Str my_exchange(const Contest& c, const std::map<Str, Str>& settings, int nr);   // without the report
bool looks_like_call(const Str& s);
// what is wrong with a contact, "" if nothing
Str contest_problem(const Contest& c, const Row& q);
void contest_fill(const Contest& c, Row& q);            // the exchange into the columns the modules of OpenLogBook use
Str cabrillo(const Contest& c, const std::vector<Row>& rows, const std::map<Str, Str>& settings);
