// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

// Colors in messages, and text that is pasted in. Plain C++, like BbsCore.h.
//
// A message's colors are WWIV's pipe codes: |00 to |15 set the color, |16 to |23 what is behind it. ANSI
// graphics become those when they are pasted, so no escape sequence is ever stored or sent to a player.

#pragma once

#include <unordered_map>
#include <cstdint>
#include <string>
#include <vector>

#include "BbsCore.h"

namespace bbs
{

// A character a player may type: not a control character, a special key, half of a surrogate pair, or one of
// the marks that make text run backwards and could disguise a name.
bool IsText(char32_t C);

struct Styled
{
	std::u32string Text;
	// One for each character.
	std::vector<uint8_t> Attrs;
	// What the next character would have.
	uint8_t Last = 7;
};

// Reads the codes. They are left out of the result, or kept and dimmed for editing.
Styled ReadCodes(const std::u32string& Raw, bool KeepCodes);

// Whether this has ANSI escape sequences.
bool IsAnsi(const std::u32string& Text);

// Makes text from outside safe to put in a message. ANSI graphics are drawn 80 columns wide, then written down
// as plain lines with color codes.
std::u32string ImportText(const std::u32string& Text);

// The screen of a terminal that nobody uses, with Text in the middle and Name and State at the bottom. It is 40
// columns by 14 rows, or 80 by 25 if the text needs that. News is shown in place of READY, such as NEW MAIL.
Screen DrawIdle(const std::string& Text, const std::string& Name, bool InUse, const std::string& News = {});

// A time that a player typed, in UTC: 2026-12-24 18:00, 12-24 18:00, 18:00, or from now, such as 30m, 2h or 3d. Without a
// year or a date it is the next such time. Nothing if it isn't one.
std::optional<int64_t> ReadTime(const std::string& Text, int64_t Now);
// How far a player's clock is from UTC, in minutes, as they typed it: +2, -6, +5:30 or UTC+2. Nothing typed, or UTC, is 0. Nothing if it isn't one.
std::optional<int> ReadZone(const std::string& Text);
// Such as UTC, UTC+2 or UTC-3:30.
std::string ZoneName(int Minutes);
// How long that is, such as 2 d 5 h. For players who don't know what UTC is for them.
std::string HowLong(int64_t Seconds);

// The texts of the screens in another language.
struct Language
{
	// Such as "de".
	std::string Code;
	// In that language itself.
	std::string Name;
	std::unordered_map<std::string, std::string> Texts;

	// The English one if there is no other.
	const std::string& Get(const std::string& English) const;
};

// Puts the values where {0}, {1} and so on are. What is in a value isn't looked at, as players write them.
std::string FillIn(const std::string& Text, const std::vector<std::string>& Values);
// Whether a translation has the same {0} and the same keys before a colon as the English text, so that nothing is lost.
bool FitsEnglish(const std::string& English, const std::string& Other);
// Reads lines like "Posted." = "Gesendet." and the one that has the language's name. Those that don't fit are left out and named in Bad.
Language ReadLanguage(const std::string& Code, const std::string& File, std::vector<std::string>* Bad = nullptr);

// Something that happened to a group, and how many times.
enum class LogKind : uint8_t { Other = 0, Death = 1, Destroyed = 2, Tame = 3 };
struct GroupLine
{
	LogKind Kind = LogKind::Other;
	std::string Text;
	int Times = 1;
};
// Reads a line of the game's log. The day and time before it and colors such as <RichColor> are left out, so that what
// happened twice is the same twice.
GroupLine ReadLogLine(const std::string& Text);
// The post about a day. Lines without text are those that there was no room for.
std::string WriteLogReport(std::vector<GroupLine> Lines, size_t MaxLength);

// The sound of new messages: two notes, one channel, 16 bits.
constexpr int kChimeRate = 22050;
std::vector<int16_t> MakeChime();

// A character of a picture, in the box and block part of Unicode.
bool IsArt(char32_t C);

} // namespace bbs
