// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

// The message board itself: what a caller sees and types. This file and BbsSession.cpp are plain C++ with
// no Unreal code, so they can be used in other engines. Text is UTF-8.

#pragma once

#include <cstdint>
#include <ctime>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace bbs
{

// The 16 classic text mode colors. A cell's Attr is Foreground | Background << 4.
namespace color
{
constexpr uint8_t Black = 0, Blue = 1, Green = 2, Cyan = 3, Red = 4, Magenta = 5, Brown = 6, LightGray = 7, DarkGray = 8,
				  LightBlue = 9, LightGreen = 10, LightCyan = 11, LightRed = 12, LightMagenta = 13, Yellow = 14, White = 15;
}

constexpr uint8_t Attr(uint8_t Foreground, uint8_t Background = color::Black)
{
	return static_cast<uint8_t>(Foreground | (Background << 4));
}

// Keys that are not characters, in Unicode's private use area.
namespace key
{
constexpr char32_t Enter = 0xE001, Back = 0xE002, Escape = 0xE003, Up = 0xE004, Down = 0xE005, Left = 0xE006, Right = 0xE007,
				   PageUp = 0xE008, PageDown = 0xE009, Home = 0xE00A, End = 0xE00B, Delete = 0xE00C, Send = 0xE00D;
// For writing. Anchor comes before a key that moves the cursor, and selects what it moves over.
constexpr char32_t Copy = 0xE00E, Cut = 0xE00F, Anchor = 0xE010, SelectAll = 0xE011, Insert = 0xE012, Preview = 0xE013, Help = 0xE014,
				   Top = 0xE015, Bottom = 0xE016;
// Says which keys the player has chosen. Their own game does the choosing.
constexpr char32_t WordStar = 0xE017, Modern = 0xE018;
// Ctrl and a letter is the control character: Ctrl+A is 1.
constexpr char32_t Ctrl(char Letter) { return static_cast<char32_t>(Letter - 'a' + 1); }
}

std::u32string Decode(const std::string& Utf8);
std::string Encode(const std::u32string& Text);

struct Cell
{
	char32_t Ch = U' ';
	uint8_t Attr = 7;
	bool operator==(const Cell&) const = default;
};

class Screen
{
public:
	Screen(int Columns, int Rows);

	int Columns() const { return Columns_; }
	int Rows() const { return Rows_; }
	const Cell& At(int X, int Y) const { return Cells_[static_cast<size_t>(Y * Columns_ + X)]; }
	std::string RowText(int Y) const;
	// The whole screen, one line per row. For tests and logs.
	std::string Text() const;

	void Clear();
	void Fill(int Y, uint8_t InAttr);
	// Writes Text at X,Y, cut off at MaxWidth or the edge of the screen. Returns the X after it.
	int Put(int X, int Y, const std::u32string& InText, uint8_t InAttr, int MaxWidth = 10000);
	int Put(int X, int Y, const std::string& InText, uint8_t InAttr, int MaxWidth = 10000);

	// Less than 0 is no cursor.
	int CursorX = -1;
	int CursorY = -1;

private:
	int Columns_;
	int Rows_;
	std::vector<Cell> Cells_;
};

struct User
{
	int64_t Id = 0;
	std::string Name;
};

// Who looks after the whole server. Nobody can act against someone at their own level or above.
namespace level
{
	constexpr int Player = 0;
	// Settles reports, deletes messages, and mutes and bans players.
	constexpr int Moderator = 1;
	// Also chooses the moderators, and sets up the server's own boards.
	constexpr int Sysop = 2;
}

// What the server's staff have decided about a player.
struct Standing
{
	int Level = level::Player;
	// The part of it that comes from the server's settings, which can't be changed on a terminal.
	int FixedLevel = level::Player;
	// The highest of any character on the same account. Mutes and bans are for all of them.
	int AccountLevel = level::Player;
	// When it ends. 0 is not now, and kForever is never.
	int64_t MutedUntil = 0;
	int64_t BannedUntil = 0;
};
constexpr int64_t kForever = 253402300799;

struct PlayerInfo
{
	User Who;
	int64_t LastSeen = 0;
	Standing State;
};

// Something a player reported, as it was then, so that deleting it doesn't hide it.
struct Report
{
	enum class What { Post = 0, Mail = 1, Look = 2, Offer = 3, Event = 4 };

	int64_t Id = 0;
	What Kind = What::Post;
	// The message, or for Look the system whose name and idle screen it is.
	int64_t TargetId = 0;
	// 0 if it isn't known.
	int64_t AuthorId = 0;
	std::string Author;
	std::string Place;
	std::string Subject;
	std::string Body;
	// Filled in by the store: the first player to report it, and how many did.
	User Reporter;
	int Reporters = 0;
	int64_t At = 0;
};
enum class ReportResult { Sent, Already, Settled, TooMany, Failed };

struct LogLine
{
	int64_t At = 0;
	std::string Who;
	std::string What;
};

// The server's own system, which everyone can use.
constexpr int64_t kMainSystem = 1;

enum class Visitors { None = 0, Read = 1, Post = 2 };

// A set of boards with one host: the server, or a group of players such as a tribe or clan. Together the
// systems are a network, but all of it is in this one database.
struct System
{
	int64_t Id = 0;
	std::string Name;
	// The group that runs it. Empty for the server's own.
	std::string GroupKey;
	Visitors Access = Visitors::None;
	// For its terminals. Two of kGlows: the lights and the sign, and the trim. Less than 0 is the trim's own copper.
	int Color = 0;
	int Color2 = -1;
	// What their screens show while nobody uses them, with color codes. Empty is their names.
	std::string Idle;
	// Who wrote that. 0 if it isn't known.
	int64_t IdleBy = 0;
};

// A group's system, with what is needed to move or close it.
struct GroupBoard
{
	// Its GroupKey is the last one it had, if it is closed.
	System Info;
	// Who last led the group, as far as the board knows.
	User Leader;
	int64_t LeaderSeen = 0;
	// 0 if it is open. A closed one can be opened again for kReopenDays.
	int64_t ClosedAt = 0;
	// The group that may take it over, and whose leader was asked. Empty if none.
	std::string OfferedTo;
	User OfferedPlayer;
	int Boards = 0;
	int Messages = 0;
};
constexpr int kReopenDays = 14;

// The colors a group can give its terminals. The first is the server's own.
struct Glow
{
	const char* Name;
	// The nearest color for text.
	uint8_t Text;
	float R, G, B;
};
inline constexpr Glow kGlows[] = {
	{"Cyan", color::LightCyan, 0.05f, 0.75f, 1.f}, {"Amber", color::Yellow, 1.f, 0.42f, 0.02f},	 {"Green", color::LightGreen, 0.06f, 1.f, 0.12f},
	{"Red", color::LightRed, 1.f, 0.035f, 0.03f},  {"Purple", color::LightMagenta, 0.5f, 0.06f, 1.f}, {"Blue", color::LightBlue, 0.03f, 0.12f, 1.f},
	{"White", color::White, 0.9f, 0.9f, 0.9f},
};
inline constexpr int kGlowCount = static_cast<int>(sizeof(kGlows) / sizeof(kGlows[0]));
// Any number, so that one from a newer version is no trouble.
constexpr const Glow& GetGlow(int Color) { return kGlows[Color >= 0 && Color < kGlowCount ? Color : 0]; }
// What a group's system starts with: the first 30 all differ, and none has the server's color.
constexpr int StartColor(int64_t SystemId) { return 1 + static_cast<int>((SystemId - 2) % 6); }
constexpr int StartColor2(int64_t SystemId) { return 1 + static_cast<int>((SystemId - 2) % 6 + 1 + (3 + (SystemId - 2) / 6) % 5) % 6; }

// The group a player is in now. An empty Key is none.
struct Group
{
	std::string Key;
	std::string Name;
	// May run the group's system.
	bool Leader = false;
};

// What a member may do on their own group's system. Its leader has every right, always.
namespace right
{
	// Delete and pin messages.
	constexpr int Moderate = 1;
	// Post to read-only boards.
	constexpr int Announce = 2;
	// Add, share and delete boards, and carry those of others.
	constexpr int Boards = 4;
	// The name, and what visitors may do.
	constexpr int Settings = 8;
	// Give other members rights.
	constexpr int Members = 16;
	constexpr int All = 31;
}

struct Member
{
	User Who;
	// As of the last time they used the board.
	bool Leader = false;
	int Rights = 0;
};

struct Board
{
	int64_t Id = 0;
	// The system that hosts it. Others may carry it too, if it is shared.
	int64_t SystemId = kMainSystem;
	std::string SystemName;
	bool Shared = false;
	// Only for the group that hosts it, whatever its visitors may do. It can't be shared.
	bool MembersOnly = false;
	// Only filled in by NetworkBoards.
	bool Carried = false;
	std::string Tag;
	std::string Name;
	std::string Description;
	bool ReadOnly = false;
	int Messages = 0;
	int Unread = 0;
};

// A message on a board, or private mail.
struct Message
{
	int64_t Id = 0;
	int64_t AuthorId = 0;
	std::string Author;
	std::string Subject;
	int64_t PostedAt = 0;
	bool Unread = false;
	// A pinned post, or mail that its reader saved. It is only dropped for age when everything else has been.
	bool Kept = false;
	// The message that started the conversation, which may be gone. 0 for mail.
	int64_t Thread = 0;
	// Only filled in by searches.
	int64_t BoardId = 0;
	// Not filled in by lists.
	std::string Body;
};

// The choices of a post that is a poll.
struct Poll
{
	struct Choice
	{
		std::string Text;
		int Votes = 0;
	};
	std::vector<Choice> Choices;
	// What this player chose, from 0. Less than 0 is nothing yet.
	int Mine = -1;
	int64_t EndsAt = 0;
	bool Ended = false;
	int Total() const
	{
		int Out = 0;
		for (const Choice& C : Choices)
		{
			Out += C.Votes;
		}
		return Out;
	}
};
constexpr size_t kMaxChoices = 8;
constexpr size_t kMaxFound = 100;
constexpr int kMaxChoice = 28;

// Something a player sells or wants, on the trade board. The players hand it over themselves, in the game.
struct Offer
{
	int64_t Id = 0;
	User By;
	// They want it, and don't have it.
	bool Wanted = false;
	std::string Item;
	// What for. Empty is whatever somebody offers.
	std::string Price;
	int64_t PostedAt = 0;
	int64_t EndsAt = 0;
};

// Something that happens at a time, on the calendar of the server or a group.
struct Event
{
	int64_t Id = 0;
	int64_t SystemId = kMainSystem;
	std::string SystemName;
	User By;
	std::string Title;
	// Where it is, and what to bring. May be empty.
	std::string Place;
	int64_t StartsAt = 0;
	// How many have said that they are coming, and whether this player has.
	int Coming = 0;
	bool Mine = false;
};
// How long an event stays on the calendar once it has started, and how long before it players are reminded, in seconds.
constexpr int64_t kEventShown = 3 * 3600;
constexpr int64_t kEventSoon = 15 * 60;

// What the server's staff tell everyone.
struct Announcement
{
	int64_t Id = 0;
	User By;
	std::string Text;
	int64_t PostedAt = 0;
	int64_t EndsAt = 0;
};

class Store
{
public:
	virtual ~Store() = default;

	// The boards that a system hosts or carries.
	virtual std::vector<Board> Boards(int64_t UserId, int64_t SystemId = kMainSystem) = 0;
	// Pinned ones and then the rest, each newest first, without the text.
	// The conversation with the newest message first, and in each the oldest first.
	virtual std::vector<Message> Messages(int64_t UserId, int64_t BoardId) = 0;
	// Those with this in the subject, the text or the author's name, newest first. Without Boards it is the player's mail.
	virtual std::vector<Message> Search(int64_t UserId, const std::vector<int64_t>& Boards, const std::string& Text) = 0;
	// Also marks it as read.
	virtual std::optional<Message> Read(int64_t UserId, int64_t MessageId) = 0;
	// GroupKey is the group that the player is in now, if any. The limits treat a player without one as a group.
	// With Choices it is a poll. ReplyTo is a message on the same board.
	virtual bool Post(int64_t UserId, int64_t BoardId, const std::string& Subject, const std::string& Body, const std::string& GroupKey = {}, const std::vector<std::string>& Choices = {}, int64_t ReplyTo = 0) = 0;
	// Nothing if the message isn't a poll.
	virtual std::optional<Poll> GetPoll(int64_t UserId, int64_t MessageId) = 0;
	// Those on a board that haven't ended, and that this player's account hasn't voted in. Without the text.
	virtual std::vector<Message> OpenPolls(int64_t UserId, int64_t BoardId) = 0;
	// One for each account, in place of any they had. False if it has ended or is gone.
	virtual bool Vote(int64_t UserId, int64_t MessageId, int Choice) = 0;
	// How many times the group has posted in the last hour to boards that it doesn't host.
	virtual int RecentPosts(int64_t UserId, const std::string& GroupKey) = 0;
	virtual bool DeleteMessage(int64_t MessageId) = 0;
	virtual bool SetPinned(int64_t MessageId, bool Pinned) = 0;

	// The server's own first.
	virtual std::vector<System> Systems() = 0;
	virtual std::optional<System> GetSystem(int64_t SystemId) = 0;
	virtual std::optional<System> SystemOfGroup(const std::string& GroupKey) = 0;
	// These return 0 or false if another system has the name.
	virtual int64_t CreateSystem(const std::string& GroupKey, const std::string& Name) = 0;
	virtual bool UpdateSystem(int64_t SystemId, const std::string& Name, Visitors Access) = 0;
	virtual int64_t AddBoard(int64_t SystemId, const std::string& Name) = 0;
	virtual bool UpdateBoard(int64_t BoardId, bool Shared, bool ReadOnly) = 0;
	virtual bool DeleteBoard(int64_t BoardId) = 0;
	// The boards that other systems share.
	virtual void SetColors(int64_t SystemId, int Color, int Color2) = 0;
	virtual void SetIdle(int64_t SystemId, const std::string& Text, int64_t ByUser) = 0;
	virtual std::vector<Board> NetworkBoards(int64_t SystemId) = 0;
	// Notes which group a player is in now. They lose the rights they had in any other.
	virtual void SetGroup(int64_t UserId, const Group& InGroup) = 0;
	// Everyone who was in the system's group the last time they used the board.
	virtual std::vector<Member> Members(int64_t SystemId) = 0;
	virtual int Rights(int64_t SystemId, int64_t UserId) = 0;
	virtual void SetRights(int64_t SystemId, int64_t UserId, int Rights) = 0;
	virtual void SetCarried(int64_t SystemId, int64_t BoardId, bool Carried) = 0;

	// Those that haven't ended, newest first, without those of players that this one has blocked.
	virtual std::vector<Offer> Offers(int64_t UserId) = 0;
	// False if the player's account has as many as it may.
	virtual bool AddOffer(int64_t UserId, bool Wanted, const std::string& Item, const std::string& Price) = 0;
	virtual bool DeleteOffer(int64_t OfferId) = 0;

	// What is on the calendars of these systems, soonest first.
	virtual std::vector<Event> Events(int64_t UserId, const std::vector<int64_t>& Systems) = 0;
	// False if that calendar is full. The player who adds it is coming.
	virtual bool AddEvent(int64_t UserId, int64_t SystemId, const std::string& Title, const std::string& Place, int64_t StartsAt) = 0;
	virtual bool DeleteEvent(int64_t EventId) = 0;
	virtual bool SetComing(int64_t UserId, int64_t EventId, bool Coming) = 0;
	virtual std::vector<User> Coming(int64_t EventId) = 0;

	// Those that haven't ended, newest first.
	virtual std::vector<Announcement> Announcements() = 0;
	virtual bool Announce(int64_t UserId, const std::string& Text) = 0;
	virtual bool DeleteAnnouncement(int64_t Id) = 0;
	// The last one that this player has seen. 0 is none.
	virtual int64_t SeenAnnouncement(int64_t UserId) = 0;
	virtual void SetSeenAnnouncement(int64_t UserId, int64_t Id) = 0;

	// Whether a group gets a post each day about what happened to it.
	virtual bool LogReports(int64_t SystemId) = 0;
	virtual void SetLogReports(int64_t SystemId, bool On) = 0;

	// No light and no sound for new messages.
	virtual bool IsSilent(int64_t UserId) = 0;
	virtual void SetSilent(int64_t UserId, bool Silent) = 0;
	// Such as "de". Empty if they never chose one.
	// How far their clock is from UTC, in minutes. 0 if they never said.
	virtual int TimeZone(int64_t UserId) = 0;
	virtual void SetTimeZone(int64_t UserId, int Minutes) = 0;
	// Whether they chose one, or chose not to.
	virtual bool ZoneAsked(int64_t UserId) = 0;
	virtual void SetZoneAsked(int64_t UserId) = 0;
	virtual std::string Language(int64_t UserId) = 0;
	virtual void SetLanguage(int64_t UserId, const std::string& Code) = 0;

	virtual int UnreadMail(int64_t UserId) = 0;
	virtual std::vector<Message> Mail(int64_t UserId) = 0;
	virtual std::optional<Message> ReadMail(int64_t UserId, int64_t MailId) = 0;
	virtual bool SendMail(int64_t FromId, int64_t ToId, const std::string& Subject, const std::string& Body) = 0;
	virtual bool DeleteMail(int64_t UserId, int64_t MailId) = 0;
	virtual bool SetSaved(int64_t UserId, int64_t MailId, bool Saved) = 0;

	// Players called Name, or the one player that "#12" means. Names need not be unique.
	virtual std::vector<User> FindUsers(const std::string& NameOrNumber) = 0;
	// Mail from a blocked player is refused, and their posts are hidden.
	virtual void SetBlocked(int64_t UserId, int64_t OtherId, bool Blocked) = 0;
	virtual bool IsBlocked(int64_t UserId, int64_t OtherId) = 0;

	// For the server's staff.
	virtual Standing GetStanding(int64_t UserId) = 0;
	virtual bool SetLevel(int64_t UserId, int Level) = 0;
	// For this long from now. 0 ends it, and less is for good.
	virtual bool SetMuted(int64_t UserId, int64_t Seconds) = 0;
	virtual bool SetBanned(int64_t UserId, int64_t Seconds) = 0;
	// Those whose name has Filter in it, or the one that "#12" means. The last to log on come first, 200 at most.
	virtual std::vector<PlayerInfo> Players(const std::string& Filter) = 0;
	// Returns how many it deleted.
	virtual int DeletePostsOf(int64_t UserId) = 0;
	virtual ReportResult AddReport(int64_t UserId, const Report& Item) = 0;
	// Those that nobody has settled yet, oldest first.
	virtual std::vector<Report> Reports() = 0;
	virtual int ReportCount() = 0;
	// False if somebody else settled it first.
	virtual bool CloseReport(int64_t ReportId) = 0;
	virtual void AddLog(const std::string& Who, const std::string& What) = 0;
	// Newest first.
	virtual std::vector<LogLine> StaffLog() = 0;
	virtual bool RenameBoard(int64_t BoardId, const std::string& Name) = 0;

	// Every group's system, closed ones too.
	virtual std::vector<GroupBoard> GroupBoards(bool Counts = true) = 0;
	// The group a player was in the last time they used the board.
	virtual Group GroupOf(int64_t UserId) = 0;
	// Lets another group take it over. An empty key takes that back.
	virtual bool OfferSystem(int64_t SystemId, const std::string& GroupKey, int64_t ToUser) = 0;
	// Hides it from everyone. It is deleted after kReopenDays.
	virtual bool CloseSystem(int64_t SystemId) = 0;
	// Gives it to a group, and opens it if it was closed. If the group has one already, its boards move there.
	virtual bool MoveSystem(int64_t SystemId, const std::string& GroupKey) = 0;
};

// What the session needs from the game. All of these must be set.
struct Language;

struct Host
{
	std::string SystemName;
	// A warning shown on the main menu, such as that mail is not private. May be empty.
	std::string Notice;
	Group UserGroup;
	// Whether groups can have systems, and how many boards each can host.
	bool GroupSystems = false;
	int MaxGroupBoards = 8;
	// These are 0 for no limit. The store applies the first.
	int MaxGroupMessages = 1000;
	int MaxGroupPostsPerHour = 30;
	int MaxSubject = 60;
	int MaxBody = 4000;
	int MaxIdle = 2000;
	// For each player. 0 is no trade board.
	int MaxOffers = 5;
	// Those there are besides English. They must outlive the session.
	const std::vector<bbs::Language>* Languages = nullptr;
	// What the player's game is in, for those who never chose.
	std::string GameLanguage;
	// Whether a player is asked for their time zone the first time they log on.
	bool AskZone = false;
	// Whether a player sees what is new before the main menu, if anything is.
	bool NewsFirst = false;
	// The game tells what happens to groups.
	bool HasGroupLog = false;
	// On each calendar. 0 is no calendar.
	int MaxEvents = 20;
	std::function<std::vector<User>()> Online;
	// Cleans up text a player wrote, such as removing bad language.
	std::function<std::string(const std::string&)> Filter;
	std::function<std::string(int64_t)> FormatTime;
	// In seconds since 1970. What FormatTime shows should be in UTC, as that is how players type it.
	std::function<int64_t()> Now = [] { return static_cast<int64_t>(std::time(nullptr)); };
	// Why the player may not send now, or empty if they may. They keep what they wrote, and can try again.
	std::function<std::string()> WriteRefusal;
	// Why this player can only read, such as that they haven't bought the mod. Empty if they can write.
	std::function<std::string()> ReadOnlyReason = [] { return std::string(); };
	// Called after something was written. ToId is 0 for a post.
	std::function<void(int64_t ToId, int64_t BoardId)> Written;
	// Called after something was reported.
	std::function<void()> Reported;
	// False if the game is sure that a group is gone, such as a tribe that was merged into another.
	std::function<bool(const std::string& GroupKey)> GroupExists;
	// Makes a copy of everything, and says when the last one was made.
	std::function<bool()> Backup;
	std::function<std::string()> LastBackup;
};

struct Device
{
	std::string Name;
	int Columns = 80;
	int Rows = 25;
	// The tags of the boards this device can reach. Empty is all of them.
	std::vector<std::string> BoardTags;
	bool HasMail = true;
	// Whether it can connect to systems other than its own.
	bool HasNetwork = true;
	bool HasTrade = true;
	// Whose system it starts on. Empty, or a group that has none, is the server's own.
	std::string HomeGroup;
	// How fast its text appears, to say so. 0 is at once.
	int Baud = 0;
};

// One player using one device.
class Session
{
public:
	Session(Store& InStore, Host InHost, User InUser, Device InDevice);

	void Key(char32_t K);
	// Text from the player's own computer. It is only ever text, never commands.
	// Cut is whether its end is missing already.
	void Paste(const std::string& Utf8, bool Cut = false);
	// What the player just copied, once. Empty if nothing.
	std::string TakeCopied();
	// Shows a line at the bottom of the screen, such as "New mail".
	void Notify(const std::string& Text);
	// Call this about once a second, for what changes without a key, such as who is online.
	void Refresh();

	const Screen& GetScreen() const { return Screen_; }
	bool Closed() const { return Closed_; }
	// Whether the player was connected to their own group's system, and so saw what is new there.
	bool SawOwnSystem() const { return SawOwn_; }

private:
	enum class View { Main, News, Boards, Messages, Read, Mailbox, ReadMail, Online, To, Subject, Body, Network, Manage, Carry, SystemName, BoardName, Members, MemberRights, Look,
		Staff, Reports, OneReport, Players, OnePlayer, FindPlayer, Log, ServerBoards, ServerBoard, Move, OfferTo, GroupBoards,
		Trade, OneOffer, OfferItem, OfferPrice, FindOffer, PollQuestion, PollChoice, Calendar, OneEvent, EventTitle, EventWhen, EventPlace, Find, Found, Announce, Announcements, Zone };
	static bool IsField(View V);
	struct Line { size_t Start; size_t End; };
	struct MenuItem { char32_t Key; std::string Text; int New; };
	struct NewsItem
	{
		enum class What { Mail, Mailbox, Event, Poll, Board, Own, Reports, Offered };
		What Kind;
		std::string Text;
		int64_t Id = 0;
		int64_t BoardId = 0;
	};
	struct Action
	{
		enum class What { Mute, Ban, DeletePosts, Level };
		What Kind;
		std::string Text;
		int64_t Value;
	};

	// Something a player can do with a whole system.
	struct MoveItem
	{
		enum class What { Offer, TakeBack, Close, TakeOver, Reopen, Bring };
		What Kind;
		GroupBoard Board;
	};
	// What this player can do now. Those for their own system come first.
	// Without Counts, the numbers of boards and messages are 0, which is much faster.
	std::vector<MoveItem> Moves(bool Counts = true);
	// Whether it can still be done, as the list was made earlier.
	bool IsCurrent(const MoveItem& Item);
	std::string SizeOf(const GroupBoard& B) const;
	// The second press does it.
	void DoMove(const MoveItem& Item);
	void Decline(const MoveItem& Item);
	void DrawMoves(int Y, int FirstRowIndex);
	// Why a system can't go to this group. Empty if it can.
	std::string FitRefusal(int64_t SystemId, const std::string& GroupKey);
	void KeyMove(char32_t K);
	void KeyGroupBoards(char32_t K);
	void DrawMove();
	void DrawGroupBoards();
	void OfferToEntered(const std::string& Text);
	// The one player that a name or number means. Says so if there isn't one.
	std::optional<User> PickPlayer(const std::string& Text);

	// This player's level. Asked every time, like rights.
	int Level() const { return Store_.GetStanding(User_.Id).Level; }
	bool IsStaff() const { return Level() >= level::Moderator; }
	// The least level for the screen that is open.
	int ViewLevel() const;
	// Leaves what the player may no longer see. False if the session is over.
	bool CheckStanding();
	// Why this player can't act against another. Empty if they can.
	std::string StaffRefusal(int64_t UserId);
	// Why this player can't write now. Empty if they can.
	std::string MutedRefusal();
	std::string Until(int64_t Time) const;
	void Log(const std::string& What) { Store_.AddLog(NameOf(User_.Id, User_.Name), What); }
	static std::string NameOf(int64_t Id, const std::string& Name) { return Name + " #" + std::to_string(Id); }
	// The second press sends it.
	void ReportItem(const Report& Item);
	bool CanSettle(const Report& Item);
	void BackToReports();
	std::vector<Action> Actions();
	void OpenPlayer(int64_t Id, View Back);

	void KeyCalendar(char32_t K);
	void KeyOneEvent(char32_t K);
	void EventEntered(const std::string& Text);
	// The system whose calendar this player can add to from here. 0 if there is none.
	int64_t CalendarToAdd();
	bool CanRemove(const Event& E);
	void DrawCalendar();
	void DrawOneEvent();

	void KeyTrade(char32_t K);
	void KeyOneOffer(char32_t K);
	// Asks for the text of one of the trade board's fields.
	void AskTrade(View V);
	void TradeEntered(const std::string& Text);
	void ListOffers();
	void DrawTrade();
	void DrawOneOffer();
	static std::string TitleOf(const Offer& O) { return (O.Wanted ? "Wanted: " : "Selling: ") + O.Item; }

	void KeyStaff(char32_t K);
	void KeyReports(char32_t K);
	void KeyOneReport(char32_t K);
	void KeyPlayers(char32_t K);
	void KeyOnePlayer(char32_t K);
	void KeyLog(char32_t K);
	void KeyServerBoards(char32_t K);
	void DrawStaff();
	void DrawReports();
	void DrawOneReport();
	void DrawPlayers();
	void DrawOnePlayer();
	void DrawLog();
	void DrawServerBoards();

	void KeyMain(char32_t K);
	void KeyNews(char32_t K);
	void FindNews();
	void OpenNews(const NewsItem& Item);
	// From a list that isn't of one board. They say so if it is gone.
	bool GoToBoard(int64_t BoardId);
	bool OpenById(View List, int64_t Id);
	// The message to read after this one or before it, through one conversation and then the next. -1 if there is none.
	int After(int Index) const;
	int Before(int Index) const;
	// Shows those that the player hasn't seen, the oldest first. False if there are none.
	bool ShowUnseen();
	// A time as the player's own clock has it.
	std::string When(int64_t Time) const;
	void ZoneEntered(const std::string& Text);
	// A text in the player's language, and one with values where {0}, {1} and so on are. The English ones are in Languages/*.txt.
	std::string T(const std::string& Text) const;
	std::string F(const std::string& Text, const std::vector<std::string>& Values) const;
	std::string DescribeStanding(const Standing& State) const;
	void ShowNewsFirst();
	void KeyAnnounce(char32_t K);
	void KeyAnnouncements(char32_t K);
	void DrawAnnounce();
	void DrawAnnouncements();
	void StartFind();
	void FindEntered(const std::string& Text);
	void KeyFound(char32_t K);
	void DrawFound();
	void DrawNews();
	void KeyBoards(char32_t K);
	void KeyMessages(char32_t K);
	void KeyRead(char32_t K);
	void KeyOnline(char32_t K);
	void KeyNetwork(char32_t K);
	void KeyManage(char32_t K);
	void KeyCarry(char32_t K);
	void KeyMembers(char32_t K);
	void KeyLook(char32_t K);
	// Whether they may change how the terminals of LookId_ look. Reads it again as well.
	bool GetLook();
	void StartWriting();
	// How long the text being written may be.
	size_t MaxText() const;
	void KeyMemberRights(char32_t K);
	void KeyField(char32_t K);
	void KeyBody(char32_t K);
	void KeyPrefixed(char32_t Prefix, char32_t K);
	void MoveCursor(char32_t K);
	bool HasBlock() const { return BlockStart_ < BlockEnd_ && BlockEnd_ <= BodyText_.size(); }
	std::u32string BlockText() const { return HasBlock() ? BodyText_.substr(BlockStart_, BlockEnd_ - BlockStart_) : std::u32string(); }
	void ClearBlock();
	// Every change to the text goes through here. False if it would be too long.
	bool Replace(size_t Start, size_t Count, const std::u32string& With);
	// Remembers the text for undo. Edits of the same kind in a row are undone together; 0 is always on its own.
	void Remember(char Kind);

	bool IsMember(const System& S) const { return !S.GroupKey.empty() && S.GroupKey == Host_.UserGroup.Key; }
	bool CanEnter(const System& S) const;
	bool CanPost(const Board& B);
	bool CanVote() const;
	// Why this player can't post on the open board now. Empty if they can.
	std::string PostRefusal();
	void StartPoll();
	void PollEntered(const std::string& Text);
	void Vote(int Choice);
	void DrawPoll();
	bool CanDelete(const Board& B);
	// This player's rights on their own group's system. Asked every time, so a right that is taken away is gone at once.
	int OwnRights();
	// Whether they have the right on this system. Never on another group's.
	bool Has(int64_t SystemId, int Right);
	// Has for the system they are running, and says so if not.
	bool Need(int Right);
	// Why this player can't change one of Member_'s rights. Empty if they can.
	std::string RightsRefusal(int Right);
	// Their group's system, if it has one and they have any rights there.
	std::optional<System> OwnSystem();
	System MainSystem() const;
	void Connect(const System& S);
	// The open board as it is now, or nothing if it has gone from this system.
	std::optional<Board> FreshBoard();
	std::vector<MenuItem> Menu();
	void NameEntered(const std::string& Name);

	void Open(View V);
	void OpenItem(int Index);
	void Compose(bool bMail, View Back);
	void Finish();
	bool MoveSelection(char32_t K, int Count);
	void Say(const std::string& Text, bool bError = false);

	void Draw();
	void DrawMain();
	void DrawBoards();
	void DrawMessages();
	void DrawRead();
	void DrawOnline();
	void DrawNetwork();
	void DrawManage();
	void DrawCarry();
	void DrawMembers();
	void DrawLook();
	void DrawMemberRights();
	void DrawRow(int Y, bool bSelected, const std::string& Left, const std::string& Right, uint8_t LeftAttr);
	void DrawField();
	void DrawBody();
	void DrawEditorKeys();
	void DrawStyled(int X, int Y, const struct Styled& Text, size_t Start, size_t End, size_t SelectStart = 0, size_t SelectEnd = 0);
	// A message as it is read, with its colors.
	void DrawMessage(const std::u32string& Raw);
	int ListTop(int Selected, int Count) const;
	int FirstRow() const { return 2; }
	int ListRows() const { return Screen_.Rows() - 5; }

	// Lines of a picture can be cut off instead, as wrapping them would scramble it.
	static std::vector<Line> Wrap(const std::u32string& Text, int Width, bool bCutArt = false);
	static size_t LineAt(const std::vector<Line>& Lines, size_t Cursor);

	Store& Store_;
	Host Host_;
	User User_;
	Device Device_;
	Screen Screen_;

	View View_ = View::Main;
	bool Closed_ = false;
	bool SawOwn_ = false;
	int Selected_ = 0;
	// The key of the highlighted line of the main menu.
	char32_t MenuKey_ = 0;
	// Null is English.
	const bbs::Language* Language_ = nullptr;
	// How far the player's clock is from UTC, in minutes.
	int Zone_ = 0;
	// They are asked before anything else, and may say no.
	bool ZoneFirst_ = false;
	// After the time zone, on the first time: what the staff tell everyone, or what is new.
	void ShowFirst();
	std::string Status_;
	bool StatusIsError_ = false;
	std::string Help_;
	bool DeleteArmed_ = false;
	bool ReportArmed_ = false;
	bool ActionArmed_ = false;

	// The system that is connected, and the one the device starts on.
	System System_;
	System Home_;
	std::vector<System> Systems_;
	// What the modem said, at the top of the main menu.
	std::string Banner_;
	// What the group's leader is changing.
	std::optional<System> Own_;
	std::vector<Board> OwnBoards_;
	std::vector<Board> NetworkBoards_;
	std::vector<Member> Members_;
	// Whose terminals are being changed, and where that was opened from.
	int64_t LookId_ = 0;
	View LookBack_ = View::Main;
	System Look_;
	// The text being written is for their idle screen.
	bool WritingIdle_ = false;
	std::vector<Report> Reports_;
	Report Report_;
	int ReportRow_ = 0;
	std::vector<PlayerInfo> Players_;
	std::string PlayerFilter_;
	PlayerInfo Player_;
	View PlayerBack_ = View::Players;
	std::vector<LogLine> Log_;
	std::vector<Board> ServerBoards_;
	std::vector<MoveItem> Moves_;
	std::vector<GroupBoard> GroupBoards_;
	// The system that staff are giving to a group. 0 if a leader is offering their own.
	int64_t GiveId_ = 0;
	// The server's board that is getting another name. 0 for a new one.
	int64_t RenameId_ = 0;
	// What is being answered on a board. 0 is a new message.
	int64_t ReplyTo_ = 0;
	std::vector<Announcement> Announcements_;
	Announcement Announcement_;
	// It came by itself, before anything else.
	bool AnnounceFirst_ = false;
	bool WritingAnnouncement_ = false;
	std::vector<Message> Found_;
	std::string FindText_;
	int FoundIndex_ = 0;
	View FindBack_ = View::Boards;
	// Reading something that was found, so leaving it goes back to what else was.
	bool FromFound_ = false;
	std::vector<NewsItem> News_;
	// What is new came before the menu, so leaving it is logging off.
	bool NewsFirst_ = false;
	std::vector<Event> Events_;
	Event Event_;
	int EventIndex_ = 0;
	std::vector<User> Coming_;
	std::vector<Offer> Offers_;
	Offer Offer_;
	int OfferIndex_ = 0;
	enum class Show { All, Selling, Wanted, Mine };
	Show Show_ = Show::All;
	std::string OfferFilter_;
	Member Member_;
	std::u32string NameText_;

	std::vector<Board> Boards_;
	int BoardIndex_ = 0;
	std::vector<Message> Items_;
	int ItemIndex_ = 0;
	Message Current_;
	// The choices of Current_, if it is a poll.
	std::optional<Poll> Poll_;
	// Those of the poll being written.
	std::vector<std::string> NewChoices_;
	int Scroll_ = 0;

	// What is being written.
	bool WritingMail_ = false;
	View WriteBack_ = View::Main;
	User To_;
	std::u32string ToText_;
	std::u32string SubjectText_;
	std::u32string BodyText_;
	size_t Cursor_ = 0;
	// What is marked. Nothing, unless the start is before the end.
	size_t BlockStart_ = 0;
	size_t BlockEnd_ = 0;
	// Marked by moving with Shift, so moving without it unmarks it, and typing replaces it.
	bool ShiftBlock_ = false;
	size_t Anchor_ = 0;
	bool AnchorNext_ = false;
	bool Overtype_ = false;
	// The first key of a WordStar command, such as Ctrl+K. 0 if there is none.
	char32_t Prefix_ = 0;
	bool Preview_ = false;
	// Which page of the list of keys is open. 0 is none.
	int HelpPage_ = 0;
	struct Undo { std::u32string Text; size_t Cursor; };
	std::vector<Undo> Undo_;
	char LastEdit_ = 0;
	std::string Copied_;
};

} // namespace bbs
