#pragma once

namespace mampod {

// SQLite storage for the library. Used only by LibrarySession, on its thread.
class LibraryDatabase {
public:
    LibraryDatabase();
    ~LibraryDatabase();
};

}  // namespace mampod
