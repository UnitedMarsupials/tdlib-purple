#ifndef _POLL_DRAFT_H
#define _POLL_DRAFT_H

#include <ctime>
#include <string>
#include <vector>

// A poll as the user makes it, before it is sent: of no protocol, for a library both this plugin
// and purple-gowhatsapp may share, each sending it as its protocol can.
struct PollDraft {
    std::string              question;
    std::string              description;
    std::vector<std::string> options;
    bool                     anonymous       = true;
    bool                     multipleAnswers = false;
    bool                     revoting        = true;  // the answer may be changed
    bool                     addingOptions   = false; // voters may add answers
    bool                     shuffle         = false; // the answers shown in an order of each voter's own
    bool                     hideResults     = false; // until the poll closes
    bool                     membersOnly     = false; // of a day's standing or more; in channels
    std::vector<std::string> countries;               // whose people may vote, all if none; in channels
    bool                     quiz            = false;
    std::vector<int>         correct;                 // a quiz's correct answers, by their index
    std::string              explanation;             // shown to those who answered a quiz wrong
    int                      openPeriod      = 0;     // seconds it stays open, or 0
    time_t                   closeDate       = 0;     // when it closes, or 0
};

// What the protocol and the chat allow; a limit of 0 is not known, and not checked.
struct PollLimits {
    unsigned questionLength    = 255;
    unsigned optionLength      = 100;
    unsigned explanationLength = 200;
    unsigned descriptionLength = 0;
    unsigned maxOptions        = 0;
    unsigned maxOpenPeriod     = 0;
    unsigned maxCountries      = 0;
    bool     channel           = false; // anonymous only; members-only and countries offered
};

// What is wrong with the draft, for the user to put right, or empty: the protocol's own checks
// may still refuse it, but not for anything said here.
std::string checkPollDraft(const PollDraft &draft, const PollLimits &limits, time_t now);

// "UA, pl de" as ISO 3166-1 codes, upper case, each once; false if any is not two letters
bool parseCountryCodes(const std::string &text, std::vector<std::string> &codes);

// "2026-12-31 18:00" in local time; false if it is not that
bool parseCloseDate(const std::string &text, time_t &date);

#endif
