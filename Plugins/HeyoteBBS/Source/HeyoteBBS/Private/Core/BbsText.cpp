// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#include "BbsText.h"

#include <optional>
#include <set>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <utility>

#include "BbsCore.h"

namespace bbs
{

static constexpr int kArtColumns = 80;
static constexpr int kArtRows = 200;

// The upper half of the characters of DOS, which is what ANSI graphics are drawn with.
static constexpr char32_t kDos[] = U"\u00C7\u00FC\u00E9\u00E2\u00E4\u00E0\u00E5\u00E7\u00EA\u00EB\u00E8\u00EF\u00EE\u00EC\u00C4\u00C5\u00C9\u00E6\u00C6\u00F4\u00F6\u00F2\u00FB\u00F9\u00FF\u00D6\u00DC\u00A2\u00A3\u00A5\u20A7\u0192"
								   U"\u00E1\u00ED\u00F3\u00FA\u00F1\u00D1\u00AA\u00BA\u00BF\u2310\u00AC\u00BD\u00BC\u00A1\u00AB\u00BB\u2591\u2592\u2593\u2502\u2524\u2561\u2562\u2556\u2555\u2563\u2551\u2557\u255D\u255C\u255B\u2510"
								   U"\u2514\u2534\u252C\u251C\u2500\u253C\u255E\u255F\u255A\u2554\u2569\u2566\u2560\u2550\u256C\u2567\u2568\u2564\u2565\u2559\u2558\u2552\u2553\u256B\u256A\u2518\u250C\u2588\u2584\u258C\u2590\u2580"
								   U"\u03B1\u00DF\u0393\u03C0\u03A3\u03C3\u00B5\u03C4\u03A6\u0398\u03A9\u03B4\u221E\u03C6\u03B5\u2229\u2261\u00B1\u2265\u2264\u2320\u2321\u00F7\u2248\u00B0\u2219\u00B7\u221A\u207F\u00B2\u25A0\u00A0";

// What Windows makes of the bytes 0x80 to 0x9F.
static constexpr char32_t kWindows[32] = {0x20AC, 0x81, 0x201A, 0x192, 0x201E, 0x2026, 0x2020, 0x2021, 0x2C6, 0x2030, 0x160, 0x2039, 0x152, 0x8D, 0x17D, 0x8F, 0x90, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x2DC, 0x2122, 0x161, 0x203A, 0x153, 0x9D, 0x17E, 0x178};

bool IsText(char32_t C)
{
	return C >= 32 && C != 127 && !(C >= 0x80 && C < 0xA0) && !(C >= 0xD800 && C < 0xF900) && C < 0xFFF0 &&
		   !(C >= 0x200B && C <= 0x200F) && !(C >= 0x2028 && C <= 0x202E) && !(C >= 0x2060 && C <= 0x206F) && C != 0xFEFF;
}

bool IsArt(char32_t C)
{
	return C >= 0x2500 && C <= 0x25A0;
}

Styled ReadCodes(const std::u32string& Raw, bool KeepCodes)
{
	Styled Out;
	const auto IsDigit = [](char32_t C) { return C >= U'0' && C <= U'9'; };
	for (size_t i = 0; i < Raw.size(); ++i)
	{
		if (Raw[i] == U'|' && i + 2 < Raw.size() && IsDigit(Raw[i + 1]) && IsDigit(Raw[i + 2]))
		{
			const int Code = static_cast<int>(Raw[i + 1] - U'0') * 10 + static_cast<int>(Raw[i + 2] - U'0');
			if (Code < 24)
			{
				Out.Last = Code < 16 ? Attr(static_cast<uint8_t>(Code), Out.Last >> 4) : Attr(Out.Last & 15, static_cast<uint8_t>(Code - 16));
				if (KeepCodes)
				{
					Out.Text.append(Raw, i, 3);
					Out.Attrs.insert(Out.Attrs.end(), 3, Attr(color::DarkGray));
				}
				i += 2;
				continue;
			}
		}
		Out.Text += Raw[i];
		Out.Attrs.push_back(Out.Last);
	}
	return Out;
}

bool IsAnsi(const std::u32string& Text)
{
	return Text.find(U"\x1b[") != std::u32string::npos;
}

// A picture that was opened in a text editor has the right bytes, but shown as Windows' characters instead of
// those of DOS. This turns them back, if that is all there is.
static std::u32string FixDos(const std::u32string& Text)
{
	std::u32string Out = Text;
	for (char32_t& C : Out)
	{
		if (C < 0x80)
		{
			continue;
		}
		const auto Found = std::find(std::begin(kWindows), std::end(kWindows), C);
		const size_t Byte = Found != std::end(kWindows) ? 0x80 + static_cast<size_t>(Found - std::begin(kWindows)) : C;
		if (Byte > 0xFF)
		{
			return Text;
		}
		C = kDos[Byte - 0x80];
	}
	return Out;
}

std::optional<int64_t> ReadTime(const std::string& Text, int64_t Now)
{
	using namespace std::chrono;
	// The numbers, and what is between them.
	std::vector<int64_t> Numbers;
	std::string Shape;
	for (size_t i = 0; i < Text.size();)
	{
		if (Text[i] >= '0' && Text[i] <= '9')
		{
			const size_t Start = i;
			while (i < Text.size() && Text[i] >= '0' && Text[i] <= '9')
			{
				++i;
			}
			if (i - Start > 4)
			{
				return std::nullopt;
			}
			Numbers.push_back(std::atoi(Text.substr(Start, i - Start).c_str()));
			Shape += '0';
			continue;
		}
		const char C = Text[i++];
		Shape += C >= 'A' && C <= 'Z' ? static_cast<char>(C + 32) : C;
	}
	if (Shape == "0m" || Shape == "0h" || Shape == "0d")
	{
		return Now + Numbers[0] * (Shape[1] == 'm' ? 60 : Shape[1] == 'h' ? 3600 : 86400);
	}
	const bool bYear = Shape == "0-0-0 0:0";
	const bool bDate = bYear || Shape == "0-0 0:0";
	if (!bDate && Shape != "0:0")
	{
		return std::nullopt;
	}
	const int64_t Minute = Numbers.back();
	const int64_t Hour = Numbers[Numbers.size() - 2];
	if (Minute > 59 || Hour > 23)
	{
		return std::nullopt;
	}
	const int64_t Time = Hour * 3600 + Minute * 60;
	const sys_days Today = floor<days>(sys_seconds(seconds(Now)));
	const auto At = [Time](sys_days Day) { return static_cast<int64_t>(duration_cast<seconds>(Day.time_since_epoch()).count()) + Time; };
	if (!bDate)
	{
		return At(Today) > Now ? At(Today) : At(Today + days(1));
	}
	const size_t First = bYear ? 1 : 0;
	int Year = bYear ? static_cast<int>(Numbers[0]) : static_cast<int>(year_month_day(Today).year());
	// The next year too, for a day that has passed.
	for (int Try = 0; Try < (bYear ? 1 : 2); ++Try, ++Year)
	{
		const year_month_day Day{year(Year), month(static_cast<unsigned>(Numbers[First])), day(static_cast<unsigned>(Numbers[First + 1]))};
		if (Day.ok() && (bYear || At(sys_days(Day)) > Now))
		{
			return At(sys_days(Day));
		}
	}
	return std::nullopt;
}

std::optional<int> ReadZone(const std::string& Text)
{
	std::string Rest;
	for (const char C : Text)
	{
		if (C != ' ')
		{
			Rest += static_cast<char>(C >= 'a' && C <= 'z' ? C - 32 : C);
		}
	}
	if (Rest.starts_with("UTC") || Rest.starts_with("GMT"))
	{
		Rest.erase(0, 3);
	}
	if (Rest.empty())
	{
		return 0;
	}
	const bool bWest = Rest[0] == '-';
	if (Rest[0] == '+' || Rest[0] == '-')
	{
		Rest.erase(0, 1);
	}
	const auto Number = [](const std::string& Digits, int Most) -> std::optional<int> {
		if (Digits.empty() || Digits.size() > 2 || Digits.find_first_not_of("0123456789") != std::string::npos)
		{
			return std::nullopt;
		}
		const int Value = std::stoi(Digits);
		return Value <= Most ? std::optional<int>(Value) : std::nullopt;
	};
	const size_t Colon = Rest.find(':');
	const auto Hours = Number(Rest.substr(0, Colon), 14);
	const auto Minutes = Colon == std::string::npos ? std::optional<int>(0) : Number(Rest.substr(Colon + 1), 59);
	if (!Hours || !Minutes)
	{
		return std::nullopt;
	}
	// The world's clocks are from 12 hours behind to 14 ahead.
	const int All = (*Hours * 60 + *Minutes) * (bWest ? -1 : 1);
	return All >= -12 * 60 && All <= 14 * 60 ? std::optional<int>(All) : std::nullopt;
}

std::string ZoneName(int Minutes)
{
	if (Minutes == 0)
	{
		return "UTC";
	}
	const int Size = Minutes < 0 ? -Minutes : Minutes;
	const std::string Part = Size % 60 == 0 ? "" : std::string(Size % 60 < 10 ? ":0" : ":") + std::to_string(Size % 60);
	return std::string(Minutes < 0 ? "UTC-" : "UTC+") + std::to_string(Size / 60) + Part;
}

std::string HowLong(int64_t Seconds)
{
	const int64_t Minutes = std::max<int64_t>(0, Seconds) / 60;
	const auto Two = [](int64_t Large, const char* LargeUnit, int64_t Small, const char* SmallUnit) {
		return std::to_string(Large) + LargeUnit + (Small > 0 ? " " + std::to_string(Small) + SmallUnit : "");
	};
	return Minutes >= 1440 ? Two(Minutes / 1440, " d", Minutes % 1440 / 60, " h") : Minutes >= 60 ? Two(Minutes / 60, " h", Minutes % 60, " min") : std::to_string(Minutes) + " min";
}

const std::string& Language::Get(const std::string& English) const
{
	const auto Found = Texts.find(English);
	return Found == Texts.end() ? English : Found->second;
}

std::string FillIn(const std::string& Text, const std::vector<std::string>& Values)
{
	std::string Out;
	for (size_t i = 0; i < Text.size(); ++i)
	{
		if (Text[i] == '{' && i + 2 < Text.size() && Text[i + 2] == '}' && Text[i + 1] >= '0' && Text[i + 1] < '0' + static_cast<int>(Values.size()))
		{
			Out += Values[static_cast<size_t>(Text[i + 1] - '0')];
			i += 2;
		}
		else
		{
			Out += Text[i];
		}
	}
	return Out;
}

bool FitsEnglish(const std::string& English, const std::string& Other)
{
	const auto Parts = [](const std::string& Text) {
		std::multiset<std::string> Out;
		for (size_t i = 0; i < Text.size(); ++i)
		{
			if (Text[i] == '{')
			{
				Out.insert(Text.substr(i, 3));
			}
			// A key is right before the colon, and what it does is right after it.
			else if (Text[i] == ':' && i > 0 && i + 1 < Text.size() && Text[i + 1] != ' ' && Text[i + 1] != '{' && Text[i - 1] != '}')
			{
				const size_t Space = Text.rfind(' ', i);
				Out.insert(Text.substr(Space == std::string::npos ? 0 : Space + 1, i - (Space == std::string::npos ? 0 : Space + 1)));
			}
		}
		return Out;
	};
	const auto Ends = [](const std::string& Text) { return Text.size() - std::min(Text.size(), Text.find_last_not_of(' ') + 1); };
	return !Other.empty() && Parts(English) == Parts(Other) && Ends(English) == Ends(Other);
}

Language ReadLanguage(const std::string& Code, const std::string& File, std::vector<std::string>* Bad)
{
	Language Out;
	Out.Code = Code;
	const auto Quoted = [](const std::string& Line, size_t& At) -> std::optional<std::string> {
		At = Line.find('"', At);
		if (At == std::string::npos)
		{
			return std::nullopt;
		}
		std::string Text;
		for (++At; At < Line.size(); ++At)
		{
			if (Line[At] == '"')
			{
				++At;
				return Text;
			}
			At += Line[At] == '\\' && At + 1 < Line.size() ? 1 : 0;
			Text += Line[At];
		}
		return std::nullopt;
	};
	for (size_t Start = 0; Start < File.size();)
	{
		const size_t End = std::min(File.find('\n', Start), File.size());
		const std::string Line = File.substr(Start, End - Start);
		Start = End + 1;
		if (Line.empty() || Line[0] == '#' || Line[0] == '\r')
		{
			continue;
		}
		size_t At = 0;
		const auto English = Quoted(Line, At);
		const auto Other = English ? Quoted(Line, At) : std::nullopt;
		if (Other && *English == "English")
		{
			Out.Name = *Other;
		}
		else if (Other && FitsEnglish(*English, *Other))
		{
			Out.Texts[*English] = *Other;
		}
		else if (Bad)
		{
			Bad->push_back(Line);
		}
	}
	return Out;
}

GroupLine ReadLogLine(const std::string& Text)
{
	GroupLine Out;
	bool bTag = false;
	for (const char C : Text)
	{
		// Nothing that could be a code for colors or for the screen.
		if (C == '<' || C == '>')
		{
			bTag = C == '<';
		}
		else if (!bTag)
		{
			Out.Text += static_cast<unsigned char>(C) < 32 ? ' ' : C;
		}
	}
	// Day 12, 03:04:05:
	if (Out.Text.starts_with("Day "))
	{
		size_t At = 4;
		while (At < Out.Text.size() && ((Out.Text[At] >= '0' && Out.Text[At] <= '9') || Out.Text[At] == ',' || Out.Text[At] == ' ' || Out.Text[At] == ':'))
		{
			++At;
		}
		const size_t Colon = Out.Text.rfind(": ", At);
		if (Colon != std::string::npos && Colon > 4)
		{
			Out.Text.erase(0, Colon + 2);
		}
	}
	const size_t First = Out.Text.find_first_not_of(' ');
	Out.Text = First == std::string::npos ? std::string() : Out.Text.substr(First, Out.Text.find_last_not_of(' ') - First + 1);
	std::string Low = Out.Text;
	std::transform(Low.begin(), Low.end(), Low.begin(), [](char C) { return C >= 'A' && C <= 'Z' ? static_cast<char>(C + 32) : C; });
	const auto Has = [&Low](const char* Word) { return Low.find(Word) != std::string::npos; };
	Out.Kind = Has("was killed") || Has(" died") || Has("starved") ? LogKind::Death : Has("destroyed") || Has("demolished") ? LogKind::Destroyed : Has("tamed") ? LogKind::Tame : LogKind::Other;
	return Out;
}

std::string WriteLogReport(std::vector<GroupLine> Lines, size_t MaxLength)
{
	// What happened most often comes first.
	std::stable_sort(Lines.begin(), Lines.end(), [](const GroupLine& A, const GroupLine& B) { return A.Times > B.Times; });
	static constexpr std::pair<LogKind, const char*> Parts[] = {{LogKind::Death, "Deaths"}, {LogKind::Destroyed, "Destroyed"}, {LogKind::Tame, "Tamed"}, {LogKind::Other, "Also"}};
	const auto IsIn = [](LogKind Kind) { return [Kind](const GroupLine& L) { return L.Kind == Kind; }; };
	const auto Used = std::count_if(std::begin(Parts), std::end(Parts), [&](const auto& Part) { return std::any_of(Lines.begin(), Lines.end(), IsIn(Part.first)); });
	std::string Out;
	for (const auto& [Kind, Title] : Parts)
	{
		int Total = 0;
		int Left = 0;
		std::string Part;
		for (const GroupLine& L : Lines)
		{
			if (L.Kind != Kind)
			{
				continue;
			}
			Total += L.Times;
			const std::string Line = "  " + L.Text + (L.Times > 1 ? " (" + std::to_string(L.Times) + " times)" : "") + "\n";
			// Each part has its share, so that a long list of walls doesn't hide who died. 50 is for the words around it.
			if (L.Text.empty() || Part.size() + Line.size() + 50 > MaxLength / static_cast<size_t>(Used))
			{
				Left += L.Times;
				continue;
			}
			Part += Line;
		}
		if (Total > 0)
		{
			Out += (Out.empty() ? "" : "\n") + std::string(Title) + ": " + std::to_string(Total) + "\n" + Part + (Left > 0 ? "  and " + std::to_string(Left) + " more\n" : "");
		}
	}
	return Out;
}

std::vector<int16_t> MakeChime()
{
	static constexpr double Notes[] = {880.0, 1318.5};
	constexpr int Length = kChimeRate * 16 / 100;
	std::vector<int16_t> Out;
	for (const double Note : Notes)
	{
		for (int i = 0; i < Length; ++i)
		{
			const double At = static_cast<double>(i) / kChimeRate;
			// It starts and ends at nothing, or it would click.
			const double Loud = std::min(1.0, i / 100.0) * std::exp(-At * 18.0) * std::min(1.0, (Length - 1 - i) / 200.0);
			const double Angle = 6.283185307179586 * Note * At;
			Out.push_back(static_cast<int16_t>(20000.0 * Loud * (std::sin(Angle) + 0.25 * std::sin(Angle * 3.0))));
		}
	}
	return Out;
}

Screen DrawIdle(const std::string& Text, const std::string& Name, bool InUse, const std::string& News)
{
	const Styled All = ReadCodes(Decode(Text), false);
	// Where each line starts and ends.
	std::vector<std::pair<size_t, size_t>> Lines;
	size_t Widest = 0;
	for (size_t Start = 0; Start <= All.Text.size();)
	{
		const size_t End = std::min(All.Text.find(U'\n', Start), All.Text.size());
		Lines.emplace_back(Start, End);
		Widest = std::max(Widest, End - Start);
		Start = End + 1;
	}
	const bool bLarge = Widest > 40 || Lines.size() > 12;
	Screen Out(bLarge ? 80 : 40, bLarge ? 25 : 14);
	// The last two rows are for the name and the state.
	const int Rows = Out.Rows() - 2;
	const bool bPicture = std::any_of(All.Text.begin(), All.Text.end(), IsArt);
	int Y = std::max(0, (Rows - static_cast<int>(Lines.size())) / 2);
	for (size_t i = 0; i < Lines.size() && Y < Rows; ++i, ++Y)
	{
		// Each line of words is centered. A picture moves as one, or it would come apart.
		const size_t Width = bPicture ? Widest : Lines[i].second - Lines[i].first;
		int X = std::max(0, (Out.Columns() - static_cast<int>(Width)) / 2);
		for (size_t c = Lines[i].first; c < Lines[i].second; ++c)
		{
			X = Out.Put(X, Y, All.Text.substr(c, 1), All.Attrs[c]);
		}
	}
	const std::string State = InUse ? "IN USE" : News.empty() ? "READY" : News;
	const int StateX = Out.Columns() - 1 - static_cast<int>(State.size());
	Out.Put(1, Out.Rows() - 1, Name, Attr(color::DarkGray), StateX - 2);
	Out.Put(StateX, Out.Rows() - 1, State, Attr(InUse ? color::Yellow : News.empty() ? color::LightGreen : color::White));
	return Out;
}

static std::u32string ImportAnsi(const std::u32string& Text)
{
	std::vector<Cell> Cells;
	int X = 0, Y = 0, SavedX = 0, SavedY = 0;
	int Fore = 7, Back = 0;
	bool bBold = false, bReverse = false;
	// ANSI counts red as 1 and blue as 4. Text mode has them the other way around.
	static constexpr int Colors[8] = {0, 4, 2, 6, 1, 5, 3, 7};

	for (size_t i = 0; i < Text.size(); ++i)
	{
		const char32_t C = Text[i];
		if (C == 0x1A)
		{
			// The end of the picture. What follows says who drew it.
			break;
		}
		if (C == U'\r')
		{
			X = 0;
		}
		else if (C == U'\n')
		{
			X = 0;
			Y = std::min(Y + 1, kArtRows - 1);
		}
		else if (C == U'\t')
		{
			X = std::min((X / 8 + 1) * 8, kArtColumns - 1);
		}
		else if (C == 0x1B)
		{
			if (i + 1 >= Text.size() || Text[i + 1] != U'[')
			{
				continue;
			}
			std::vector<int> Args(1, 0);
			for (i += 2; i < Text.size() && (Text[i] < U'@' || Text[i] > U'~'); ++i)
			{
				if (Text[i] >= U'0' && Text[i] <= U'9')
				{
					Args.back() = std::min(Args.back() * 10 + static_cast<int>(Text[i] - U'0'), 9999);
				}
				else if (Text[i] == U';' && Args.size() < 32)
				{
					Args.push_back(0);
				}
			}
			const int N = std::max(1, Args[0]);
			switch (i < Text.size() ? Text[i] : U'\0')
			{
			case U'A': Y = std::max(0, Y - N); break;
			case U'B': Y = std::min(kArtRows - 1, Y + N); break;
			case U'C': X = std::min(kArtColumns - 1, X + N); break;
			case U'D': X = std::max(0, X - N); break;
			case U'H':
			case U'f':
				Y = std::min(kArtRows, N) - 1;
				X = std::clamp(Args.size() > 1 ? Args[1] : 1, 1, kArtColumns) - 1;
				break;
			case U'J':
				if (Args[0] == 2)
				{
					Cells.clear();
					X = Y = 0;
				}
				break;
			case U'K':
				for (size_t At = static_cast<size_t>(Y * kArtColumns + X); At < Cells.size() && At < static_cast<size_t>((Y + 1) * kArtColumns); ++At)
				{
					Cells[At] = Cell{};
				}
				break;
			case U's': SavedX = X; SavedY = Y; break;
			case U'u': X = SavedX; Y = SavedY; break;
			case U'm':
				for (size_t a = 0; a < Args.size(); ++a)
				{
					const int V = Args[a];
					if (V == 0) { Fore = 7; Back = 0; bBold = bReverse = false; }
					else if (V == 1) { bBold = true; }
					else if (V == 22) { bBold = false; }
					else if (V == 7) { bReverse = true; }
					else if (V == 27) { bReverse = false; }
					else if (V >= 30 && V <= 37) { Fore = Colors[V - 30]; }
					else if (V == 39) { Fore = 7; }
					else if (V >= 40 && V <= 47) { Back = Colors[V - 40]; }
					else if (V == 49) { Back = 0; }
					else if (V >= 90 && V <= 97) { Fore = Colors[V - 90] + 8; }
					else if (V >= 100 && V <= 107) { Back = Colors[V - 100]; }
					// The colors that text mode doesn't have.
					else if (V == 38 || V == 48) { a += a + 1 < Args.size() && Args[a + 1] == 2 ? 4 : 2; }
				}
				break;
			default: break;
			}
		}
		else if (IsText(C))
		{
			if (X >= kArtColumns)
			{
				X = 0;
				Y = std::min(Y + 1, kArtRows - 1);
			}
			const size_t At = static_cast<size_t>(Y * kArtColumns + X);
			if (At >= Cells.size())
			{
				Cells.resize(static_cast<size_t>((Y + 1) * kArtColumns));
			}
			const int Ink = Fore | (bBold ? 8 : 0);
			// Nothing here may look like a color code.
			const char32_t Safe = C == U'|' ? char32_t(0x2502) : C == 0xA0 ? U' ' : C;
			Cells[At] = Cell{Safe, bReverse ? Attr(static_cast<uint8_t>(Back), static_cast<uint8_t>(Ink & 7)) : Attr(static_cast<uint8_t>(Ink), static_cast<uint8_t>(Back))};
			++X;
		}
	}

	std::u32string Out;
	const auto Code = [&Out](int N) {
		Out += U'|';
		Out += static_cast<char32_t>(U'0' + N / 10);
		Out += static_cast<char32_t>(U'0' + N % 10);
	};
	uint8_t Now = 7;
	for (size_t Row = 0; Row < Cells.size(); Row += kArtColumns)
	{
		size_t End = Row + kArtColumns;
		while (End > Row && Cells[End - 1].Ch == U' ' && (Cells[End - 1].Attr >> 4) == 0)
		{
			--End;
		}
		for (size_t i = Row; i < End; ++i)
		{
			const Cell& C = Cells[i];
			// The color of a space can't be seen.
			if (C.Ch != U' ' && (C.Attr & 15) != (Now & 15))
			{
				Code(C.Attr & 15);
				Now = Attr(C.Attr & 15, Now >> 4);
			}
			if ((C.Attr >> 4) != (Now >> 4))
			{
				Code(16 + ((C.Attr >> 4) & 7));
				Now = Attr(Now & 15, (C.Attr >> 4) & 7);
			}
			Out += C.Ch;
		}
		Out += U'\n';
	}
	while (!Out.empty() && Out.back() == U'\n')
	{
		Out.pop_back();
	}
	// Whatever is written below it starts afresh.
	if ((Now & 15) != 7)
	{
		Code(7);
	}
	if ((Now >> 4) != 0)
	{
		Code(16);
	}
	return Out;
}

std::u32string ImportText(const std::u32string& Text)
{
	if (IsAnsi(Text))
	{
		return ImportAnsi(FixDos(Text));
	}
	std::u32string Out;
	for (size_t i = 0; i < Text.size(); ++i)
	{
		if (Text[i] == U'\n' || Text[i] == U'\r')
		{
			Out += U'\n';
			i += Text[i] == U'\r' && i + 1 < Text.size() && Text[i + 1] == U'\n' ? 1 : 0;
		}
		else if (Text[i] == U'\t')
		{
			Out += U"    ";
		}
		else if (IsText(Text[i]))
		{
			Out += Text[i];
		}
	}
	return Out;
}

} // namespace bbs
