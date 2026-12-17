// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

// The message board itself: what a caller sees and types. This file and BbsSession.cpp are plain C++ with
// no Unreal code, so they can be used in other engines. Text is UTF-8.

#pragma once

#include <cstdint>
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
	bool Moderator = false;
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
};

// The group a player is in now. An empty Key is none.
struct Group
{
	std::string Key;
	std::string Name;
	// May run the group's system.
	bool Leader = false;
};

struct Board
{
	int64_t Id = 0;
	// The system that hosts it. Others may carry it too, if it is shared.
	int64_t SystemId = kMainSystem;
	std::string SystemName;
	bool Shared = false;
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
	// Not filled in by lists.
	std::string Body;
};

class Store
{
public:
	virtual ~Store() = default;

	// The boards that a system hosts or carries.
	virtual std::vector<Board> Boards(int64_t UserId, int64_t SystemId = kMainSystem) = 0;
	// Newest first, without the text.
	virtual std::vector<Message> Messages(int64_t UserId, int64_t BoardId) = 0;
	// Also marks it as read.
	virtual std::optional<Message> Read(int64_t UserId, int64_t MessageId) = 0;
	virtual bool Post(int64_t UserId, int64_t BoardId, const std::string& Subject, const std::string& Body) = 0;
	virtual bool DeleteMessage(int64_t MessageId) = 0;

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
	virtual std::vector<Board> NetworkBoards(int64_t SystemId) = 0;
	virtual void SetCarried(int64_t SystemId, int64_t BoardId, bool Carried) = 0;

	virtual int UnreadMail(int64_t UserId) = 0;
	virtual std::vector<Message> Mail(int64_t UserId) = 0;
	virtual std::optional<Message> ReadMail(int64_t UserId, int64_t MailId) = 0;
	virtual bool SendMail(int64_t FromId, int64_t ToId, const std::string& Subject, const std::string& Body) = 0;
	virtual bool DeleteMail(int64_t UserId, int64_t MailId) = 0;

	// Players called Name, or the one player that "#12" means. Names need not be unique.
	virtual std::vector<User> FindUsers(const std::string& NameOrNumber) = 0;
	// Mail from a blocked player is refused, and their posts are hidden.
	virtual void SetBlocked(int64_t UserId, int64_t OtherId, bool Blocked) = 0;
	virtual bool IsBlocked(int64_t UserId, int64_t OtherId) = 0;
};

// What the session needs from the game. All of these must be set.
struct Host
{
	std::string SystemName;
	// A warning shown on the main menu, such as that mail is not private. May be empty.
	std::string Notice;
	Group UserGroup;
	// Whether groups can have systems, and how many boards each can host.
	bool GroupSystems = false;
	int MaxGroupBoards = 8;
	int MaxSubject = 60;
	int MaxBody = 4000;
	std::function<std::vector<User>()> Online;
	// Cleans up text a player wrote, such as removing bad language.
	std::function<std::string(const std::string&)> Filter;
	std::function<std::string(int64_t)> FormatTime;
	// Why the player may not send now, or empty if they may. They keep what they wrote, and can try again.
	std::function<std::string()> WriteRefusal;
	// Called after something was written. ToId is 0 for a post.
	std::function<void(int64_t ToId, int64_t BoardId)> Written;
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
	// Whose system it starts on. Empty, or a group that has none, is the server's own.
	std::string HomeGroup;
};

// One player using one device.
class Session
{
public:
	Session(Store& InStore, Host InHost, User InUser, Device InDevice);

	void Key(char32_t K);
	// Shows a line at the bottom of the screen, such as "New mail".
	void Notify(const std::string& Text);
	// Call this about once a second, for what changes without a key, such as who is online.
	void Refresh();

	const Screen& GetScreen() const { return Screen_; }
	bool Closed() const { return Closed_; }

private:
	enum class View { Main, Boards, Messages, Read, Mailbox, ReadMail, Online, To, Subject, Body, Network, Manage, Carry, SystemName, BoardName };
	struct Line { size_t Start; size_t End; };
	struct MenuItem { char32_t Key; std::string Text; int New; };

	void KeyMain(char32_t K);
	void KeyBoards(char32_t K);
	void KeyMessages(char32_t K);
	void KeyRead(char32_t K);
	void KeyOnline(char32_t K);
	void KeyNetwork(char32_t K);
	void KeyManage(char32_t K);
	void KeyCarry(char32_t K);
	void KeyField(char32_t K);
	void KeyBody(char32_t K);

	bool IsMember(const System& S) const { return !S.GroupKey.empty() && S.GroupKey == Host_.UserGroup.Key; }
	bool CanEnter(const System& S) const;
	bool CanPost(const Board& B);
	bool CanDelete(const Board& B);
	// The system this player may run, if their group has one.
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
	void DrawRow(int Y, bool bSelected, const std::string& Left, const std::string& Right, uint8_t LeftAttr);
	void DrawField();
	void DrawBody();
	int ListTop(int Selected, int Count) const;
	int FirstRow() const { return 2; }
	int ListRows() const { return Screen_.Rows() - 5; }

	static std::vector<Line> Wrap(const std::u32string& Text, int Width);
	static size_t LineAt(const std::vector<Line>& Lines, size_t Cursor);

	Store& Store_;
	Host Host_;
	User User_;
	Device Device_;
	Screen Screen_;

	View View_ = View::Main;
	bool Closed_ = false;
	int Selected_ = 0;
	std::string Status_;
	bool StatusIsError_ = false;
	std::string Help_;
	bool DeleteArmed_ = false;

	// The system that is connected, and the one the device starts on.
	System System_;
	System Home_;
	std::vector<System> Systems_;
	// What the group's leader is changing.
	std::optional<System> Own_;
	std::vector<Board> OwnBoards_;
	std::vector<Board> NetworkBoards_;
	std::u32string NameText_;

	std::vector<Board> Boards_;
	int BoardIndex_ = 0;
	std::vector<Message> Items_;
	int ItemIndex_ = 0;
	Message Current_;
	int Scroll_ = 0;

	// What is being written.
	bool WritingMail_ = false;
	View WriteBack_ = View::Main;
	User To_;
	std::u32string ToText_;
	std::u32string SubjectText_;
	std::u32string BodyText_;
	size_t Cursor_ = 0;
};

} // namespace bbs
