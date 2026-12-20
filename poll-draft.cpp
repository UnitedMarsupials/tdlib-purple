#include "poll-draft.h"
#include "format.h"
#include "translate.h"
#include <algorithm>
#include <cstdio>
#include <glib.h>

static unsigned getLength(const std::string &text)
{
    return g_utf8_strlen(text.c_str(), -1);
}

static bool isBlank(const std::string &text)
{
    return text.find_first_not_of(" \t\r\n") == std::string::npos;
}

std::string checkPollDraft(const PollDraft &draft, const PollLimits &limits, time_t now)
{
    if (isBlank(draft.question))
        // TRANSLATOR: Poll window, error: the question is empty
        return _("Ask a question.");
    if (limits.questionLength && (getLength(draft.question) > limits.questionLength))
        // TRANSLATOR: Poll window, error. The argument is a number of characters.
        return formatMessage(_("The question is too long: at most {} characters."), limits.questionLength);
    if (limits.descriptionLength && (getLength(draft.description) > limits.descriptionLength))
        // TRANSLATOR: Poll window, error. The argument is a number of characters.
        return formatMessage(_("The description is too long: at most {} characters."), limits.descriptionLength);

    // Voters may add the rest
    if (draft.options.empty() && draft.addingOptions)
        // TRANSLATOR: Poll window, error
        return _("Give an answer to choose.");
    if (draft.options.size() < (draft.addingOptions ? 1 : 2))
        // TRANSLATOR: Poll window, error
        return _("Give at least two answers to choose from.");
    if (limits.maxOptions && (draft.options.size() > limits.maxOptions))
        // TRANSLATOR: Poll window, error. The argument is a number of answers.
        return formatMessage(_("Too many answers: at most {}."), limits.maxOptions);
    for (size_t i = 0; i < draft.options.size(); i++) {
        if (isBlank(draft.options[i]))
            // TRANSLATOR: Poll window, error. The argument is the answer's number, 1 for the first.
            return formatMessage(_("Answer {} is empty."), i + 1);
        if (limits.optionLength && (getLength(draft.options[i]) > limits.optionLength))
            // TRANSLATOR: Poll window, error. The arguments are the answer's number, 1 for the first, and a number of characters.
            return formatMessage(_("Answer {0} is too long: at most {1} characters."),
                                 {std::to_string(i + 1), std::to_string(limits.optionLength)});
        if (std::find(draft.options.begin(), draft.options.begin() + i, draft.options[i]) != draft.options.begin() + i)
            // TRANSLATOR: Poll window, error. The argument is the answer's number, 1 for the first.
            return formatMessage(_("Answer {} is given twice."), i + 1);
    }

    if (draft.quiz) {
        if (draft.correct.empty())
            // TRANSLATOR: Poll window, error, for a quiz
            return _("Mark the correct answer.");
        if (!draft.multipleAnswers && (draft.correct.size() > 1))
            // TRANSLATOR: Poll window, error, for a quiz
            return _("Only one answer can be correct, unless several may be chosen.");
        if (limits.explanationLength && (getLength(draft.explanation) > limits.explanationLength))
            // TRANSLATOR: Poll window, error, for a quiz. The argument is a number of characters.
            return formatMessage(_("The explanation is too long: at most {} characters."),
                                 limits.explanationLength);
    }
    if (draft.addingOptions && (draft.quiz || draft.anonymous || limits.channel))
        // TRANSLATOR: Poll window, error
        return _("Voters can add answers only to a poll that is not anonymous, nor a quiz, nor in a channel.");
    if (limits.channel && !draft.anonymous)
        // TRANSLATOR: Poll window, error
        return _("A poll in a channel is anonymous.");
    if (limits.maxCountries && (draft.countries.size() > limits.maxCountries))
        // TRANSLATOR: Poll window, error. The argument is a number of countries.
        return formatMessage(_("Too many countries: at most {}."), limits.maxCountries);

    if (draft.closeDate && (draft.closeDate <= now))
        // TRANSLATOR: Poll window, error
        return _("The time to close the poll is past.");
    long open = draft.closeDate ? long(draft.closeDate - now) : draft.openPeriod;
    if (limits.maxOpenPeriod && (open > long(limits.maxOpenPeriod)))
        // TRANSLATOR: Poll window, error. The argument is a number of days.
        return formatMessage(_("A poll can stay open for at most {} days."),
                             (limits.maxOpenPeriod + 86399) / 86400);
    return std::string();
}

bool parseCountryCodes(const std::string &text, std::vector<std::string> &codes)
{
    codes.clear();
    std::string code;
    for (size_t i = 0; i <= text.size(); i++) {
        char c = (i < text.size()) ? text[i] : ' ';
        if (g_ascii_isalpha(c)) {
            code += g_ascii_toupper(c);
            continue;
        }
        if ((c != ' ') && (c != ',') && (c != ';') && (c != '\t'))
            return false;
        if (code.empty())
            continue;
        if (code.size() != 2)
            return false;
        if (std::find(codes.begin(), codes.end(), code) == codes.end())
            codes.push_back(code);
        code.clear();
    }
    return true;
}

bool parseCloseDate(const std::string &text, time_t &date)
{
    int  year, month, day, hour, minute;
    char rest;
    if (sscanf(text.c_str(), " %d-%d-%d %d:%d %c", &year, &month, &day, &hour, &minute, &rest) != 5)
        return false;
    if ((month < 1) || (month > 12) || (day < 1) || (day > 31) || (hour < 0) || (hour > 23) || (minute < 0) ||
        (minute > 59))
        return false;
    struct tm local = {};
    local.tm_year  = year - 1900;
    local.tm_mon   = month - 1;
    local.tm_mday  = day;
    local.tm_hour  = hour;
    local.tm_min   = minute;
    local.tm_isdst = -1;
    date = mktime(&local);
    // Not a day past the month's end, which mktime would take for the next month's, nor an hour
    // skipped when the clocks go forward, which it would move
    return (date != time_t(-1)) && (local.tm_year == year - 1900) && (local.tm_mon == month - 1) &&
           (local.tm_mday == day) && (local.tm_hour == hour) && (local.tm_min == minute);
}
