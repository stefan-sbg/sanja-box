#pragma once

#include <optional>
#include <string>
#include <vector>

#include "box_core/configuration.hpp"
#include "box_core/ports.hpp"

namespace sanja {

// Parent Accounts: who may use the Web App, and their sessions.
// Accounts and sessions are kept in Storage so they survive reboots.
class ParentAccounts {
public:
    ParentAccounts(Storage& storage, Crypto& crypto);

    bool isFirstRun() const { return accounts_.empty(); }
    SessionResult createFirst(const std::string& name, const std::string& password);
    SessionResult login(const std::string& name, const std::string& password);
    void logout(const std::string& token);
    AddParentOutcome add(const std::string& name, const std::string& password);
    DeleteParentOutcome remove(const std::string& name);
    std::vector<std::string> names() const;
    // Removes every Parent Account and session: the box is in first run again.
    void reset();
    std::optional<std::string> parentOfSession(const std::string& token) const;

private:
    std::string startSession(const std::string& parentName);

    Storage& storage_;
    Crypto& crypto_;
    std::vector<ParentAccount> accounts_;
    std::vector<Session> sessions_;
};

}  // namespace sanja
