// Copies of the settings and the contacts, kept as OpenLogBook keeps its own: one file for each backup, and the log as ADIF beside it.
#pragma once
#include "store.h"

struct Backup { Str version, made; Settings settings; std::vector<Row> contacts; };
Str backup_name(const Store& store, const Str& reason);                 // without the ending
void write_backup(const Store& store, const Str& path);                 // these throw with the reason
Backup read_backup(const Str& path);
Str make_backup(const Store& store, const Str& reason);                 // into the backup folder; the file. Deletes the oldest ones
Str undo_file(const Store& store);                                      // what there is now, in the data folder, before a restore
void put_back(Store& store, const Backup& b, bool contacts, bool settings);
