#include "parent_accounts.hpp"

#include <algorithm>

namespace sanja {

namespace {
// Both Parents have their own Parent Account with the same rights.
constexpr std::size_t kMaxAccounts = 2;
constexpr std::size_t kMaxNameLength = 32;
constexpr std::size_t kMinPasswordLength = 8;
constexpr std::size_t kMaxPasswordLength = 64;
// Each phone or browser that logs in holds one session for about a year.
// Beyond this many, the oldest session ends.
constexpr std::size_t kMaxSessions = 10;

bool isValidAccount(const std::string& name, const std::string& password) {
    return !name.empty() && name.size() <= kMaxNameLength && password.size() >= kMinPasswordLength &&
           password.size() <= kMaxPasswordLength;
}
}  // namespace

ParentAccounts::ParentAccounts(Storage& storage, Crypto& crypto)
    : storage_(storage),
      crypto_(crypto),
      accounts_(storage.loadParentAccounts()),
      sessions_(storage.loadSessions()) {}

SessionResult ParentAccounts::createFirst(const std::string& name, const std::string& password) {
    if (!isFirstRun()) return {SessionResult::Outcome::AlreadySetUp, {}};
    if (!isValidAccount(name, password)) return {SessionResult::Outcome::Invalid, {}};
    const std::string salt = crypto_.randomToken();
    accounts_.push_back(ParentAccount{name, salt, crypto_.hashPassword(password, salt)});
    storage_.saveParentAccounts(accounts_);
    return {SessionResult::Outcome::Ok, startSession(name)};
}

AddParentOutcome ParentAccounts::add(const std::string& name, const std::string& password) {
    if (isFirstRun() || !isValidAccount(name, password)) return AddParentOutcome::Invalid;
    const bool taken =
        std::any_of(accounts_.begin(), accounts_.end(), [&](const ParentAccount& a) { return a.name == name; });
    if (taken) return AddParentOutcome::NameTaken;
    if (accounts_.size() >= kMaxAccounts) return AddParentOutcome::Full;
    const std::string salt = crypto_.randomToken();
    accounts_.push_back(ParentAccount{name, salt, crypto_.hashPassword(password, salt)});
    storage_.saveParentAccounts(accounts_);
    return AddParentOutcome::Ok;
}

DeleteParentOutcome ParentAccounts::remove(const std::string& name) {
    const auto account =
        std::find_if(accounts_.begin(), accounts_.end(), [&](const ParentAccount& a) { return a.name == name; });
    if (account == accounts_.end()) return DeleteParentOutcome::NotFound;
    if (accounts_.size() == 1) return DeleteParentOutcome::LastParent;
    accounts_.erase(account);
    sessions_.erase(std::remove_if(sessions_.begin(), sessions_.end(),
                                   [&](const Session& s) { return s.parentName == name; }),
                    sessions_.end());
    storage_.saveParentAccounts(accounts_);
    storage_.saveSessions(sessions_);
    return DeleteParentOutcome::Ok;
}

std::vector<std::string> ParentAccounts::names() const {
    std::vector<std::string> result;
    for (const auto& account : accounts_) result.push_back(account.name);
    return result;
}

void ParentAccounts::reset() {
    accounts_.clear();
    sessions_.clear();
    storage_.saveParentAccounts(accounts_);
    storage_.saveSessions(sessions_);
}

SessionResult ParentAccounts::login(const std::string& name, const std::string& password) {
    for (const auto& account : accounts_) {
        if (account.name == name && account.passwordHash == crypto_.hashPassword(password, account.salt)) {
            return {SessionResult::Outcome::Ok, startSession(name)};
        }
    }
    return {SessionResult::Outcome::WrongCredentials, {}};
}

void ParentAccounts::logout(const std::string& token) {
    const auto it =
        std::remove_if(sessions_.begin(), sessions_.end(), [&](const Session& s) { return s.token == token; });
    if (it == sessions_.end()) return;
    sessions_.erase(it, sessions_.end());
    storage_.saveSessions(sessions_);
}

std::optional<std::string> ParentAccounts::parentOfSession(const std::string& token) const {
    const auto it =
        std::find_if(sessions_.begin(), sessions_.end(), [&](const Session& s) { return s.token == token; });
    if (it == sessions_.end()) return std::nullopt;
    return it->parentName;
}

std::string ParentAccounts::startSession(const std::string& parentName) {
    Session session{crypto_.randomToken(), parentName};
    sessions_.push_back(session);
    if (sessions_.size() > kMaxSessions) sessions_.erase(sessions_.begin());
    storage_.saveSessions(sessions_);
    return session.token;
}

}  // namespace sanja
