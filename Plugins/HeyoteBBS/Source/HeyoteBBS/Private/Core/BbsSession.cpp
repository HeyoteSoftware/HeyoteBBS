// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#include "BbsCore.h"

#include <algorithm>

namespace bbs
{

std::u32string Decode(const std::string& Utf8)
{
	std::u32string Out;
	for (size_t i = 0; i < Utf8.size();)
	{
		const auto C = static_cast<uint8_t>(Utf8[i++]);
		int Extra = C < 0x80 ? 0 : C >= 0xF0 ? 3 : C >= 0xE0 ? 2 : C >= 0xC0 ? 1 : -1;
		if (Extra < 0)
		{
			Out += U'?';
			continue;
		}
		char32_t Value = Extra == 0 ? C : C & (0x3F >> Extra);
		for (; Extra > 0 && i < Utf8.size() && (static_cast<uint8_t>(Utf8[i]) & 0xC0) == 0x80; --Extra)
		{
			Value = (Value << 6) | (static_cast<uint8_t>(Utf8[i++]) & 0x3F);
		}
		Out += Extra == 0 ? Value : U'?';
	}
	return Out;
}

std::string Encode(const std::u32string& Text)
{
	std::string Out;
	for (const char32_t C : Text)
	{
		if (C < 0x80)
		{
			Out += static_cast<char>(C);
		}
		else if (C < 0x800)
		{
			Out += static_cast<char>(0xC0 | (C >> 6));
			Out += static_cast<char>(0x80 | (C & 0x3F));
		}
		else if (C < 0x10000)
		{
			Out += static_cast<char>(0xE0 | (C >> 12));
			Out += static_cast<char>(0x80 | ((C >> 6) & 0x3F));
			Out += static_cast<char>(0x80 | (C & 0x3F));
		}
		else
		{
			Out += static_cast<char>(0xF0 | (C >> 18));
			Out += static_cast<char>(0x80 | ((C >> 12) & 0x3F));
			Out += static_cast<char>(0x80 | ((C >> 6) & 0x3F));
			Out += static_cast<char>(0x80 | (C & 0x3F));
		}
	}
	return Out;
}

// A character a player may type: not a control character, a special key, half of a surrogate pair, or one of
// the marks that make text run backwards and could disguise a name.
static bool IsText(char32_t C)
{
	return C >= 32 && C != 127 && !(C >= 0x80 && C < 0xA0) && !(C >= 0xD800 && C < 0xF900) && C < 0xFFF0 &&
		   !(C >= 0x200B && C <= 0x200F) && !(C >= 0x2028 && C <= 0x202E) && !(C >= 0x2060 && C <= 0x206F) && C != 0xFEFF;
}

static char32_t Lower(char32_t C)
{
	return C >= U'A' && C <= U'Z' ? C + 32 : C;
}

static std::string Trim(const std::string& S)
{
	const auto Start = S.find_first_not_of(" \n");
	return Start == std::string::npos ? std::string() : S.substr(Start, S.find_last_not_of(" \n") - Start + 1);
}

static std::string NameAndNumber(const std::string& Name, int64_t Id)
{
	return Name + " #" + std::to_string(Id);
}

// ---------------------------------------------------------------------------------------------- Screen

Screen::Screen(int Columns, int Rows)
	: Columns_(std::clamp(Columns, 32, 132)), Rows_(std::clamp(Rows, 12, 60)), Cells_(static_cast<size_t>(Columns_ * Rows_))
{
}

void Screen::Clear()
{
	std::fill(Cells_.begin(), Cells_.end(), Cell{});
	CursorX = CursorY = -1;
}

void Screen::Fill(int Y, uint8_t InAttr)
{
	for (int X = 0; X < Columns_; ++X)
	{
		Cells_[static_cast<size_t>(Y * Columns_ + X)] = Cell{U' ', InAttr};
	}
}

int Screen::Put(int X, int Y, const std::u32string& InText, uint8_t InAttr, int MaxWidth)
{
	if (Y < 0 || Y >= Rows_)
	{
		return X;
	}
	const int End = std::min(Columns_, X + MaxWidth);
	for (const char32_t C : InText)
	{
		if (X >= End)
		{
			break;
		}
		if (X >= 0)
		{
			Cells_[static_cast<size_t>(Y * Columns_ + X)] = Cell{IsText(C) ? C : U'?', InAttr};
		}
		++X;
	}
	return X;
}

int Screen::Put(int X, int Y, const std::string& InText, uint8_t InAttr, int MaxWidth)
{
	return Put(X, Y, Decode(InText), InAttr, MaxWidth);
}

std::string Screen::RowText(int Y) const
{
	std::u32string Row;
	for (int X = 0; X < Columns_; ++X)
	{
		Row += At(X, Y).Ch;
	}
	Row.erase(Row.find_last_not_of(U' ') + 1);
	return Encode(Row);
}

std::string Screen::Text() const
{
	std::string Out;
	for (int Y = 0; Y < Rows_; ++Y)
	{
		Out += RowText(Y) + "\n";
	}
	return Out;
}

// ---------------------------------------------------------------------------------------------- Session

static constexpr uint8_t kBar = Attr(color::White, color::Blue);
static constexpr uint8_t kNormal = Attr(color::LightGray);
static constexpr uint8_t kBright = Attr(color::White);
static constexpr uint8_t kDim = Attr(color::DarkGray);
static constexpr uint8_t kLabel = Attr(color::LightCyan);
static constexpr uint8_t kNew = Attr(color::Yellow);
static constexpr uint8_t kSelected = Attr(color::Black, color::Cyan);

Session::Session(Store& InStore, Host InHost, User InUser, Device InDevice)
	: Store_(InStore), Host_(std::move(InHost)), User_(std::move(InUser)), Device_(std::move(InDevice)),
	  Screen_(Device_.Columns, Device_.Rows)
{
	System_ = Home_ = MainSystem();
	if (!Device_.HomeGroup.empty())
	{
		if (const auto S = Store_.SystemOfGroup(Device_.HomeGroup); S && CanEnter(*S))
		{
			System_ = Home_ = *S;
		}
	}
	Open(View::Main);
	Draw();
}

System Session::MainSystem() const
{
	return System{kMainSystem, Host_.SystemName, std::string(), Visitors::Post};
}

bool Session::CanEnter(const System& S) const
{
	return S.Id == kMainSystem || User_.Moderator || (Host_.GroupSystems && (IsMember(S) || S.Access != Visitors::None));
}

bool Session::CanPost(const Board& B)
{
	if (User_.Moderator)
	{
		return true;
	}
	if (System_.Id != kMainSystem && !IsMember(System_) && System_.Access != Visitors::Post)
	{
		return false;
	}
	return !B.ReadOnly || CanDelete(B);
}

bool Session::CanDelete(const Board& B)
{
	const auto Own = OwnSystem();
	return User_.Moderator || (Own && Own->Id == B.SystemId);
}

std::optional<System> Session::OwnSystem()
{
	return Host_.GroupSystems && Host_.UserGroup.Leader && !Host_.UserGroup.Key.empty() ? Store_.SystemOfGroup(Host_.UserGroup.Key) : std::nullopt;
}

void Session::Connect(const System& S)
{
	System_ = S;
	BoardIndex_ = 0;
	ItemIndex_ = 0;
	Open(View::Main);
}

std::optional<Board> Session::FreshBoard()
{
	const int64_t Id = Boards_[static_cast<size_t>(BoardIndex_)].Id;
	for (const Board& B : Store_.Boards(User_.Id, System_.Id))
	{
		if (B.Id == Id)
		{
			return B;
		}
	}
	return std::nullopt;
}

void Session::Say(const std::string& Text, bool bError)
{
	Status_ = Text;
	StatusIsError_ = bError;
}

void Session::Notify(const std::string& Text)
{
	Say(Text);
	Draw();
}

void Session::Refresh()
{
	if (View_ == View::Online)
	{
		Draw();
	}
}

void Session::Key(char32_t K)
{
	if (Closed_)
	{
		return;
	}
	Status_.clear();
	if (System_.Id != kMainSystem)
	{
		// Its leader may have closed it to visitors, or it may be gone.
		const auto Now = Store_.GetSystem(System_.Id);
		if (!Now || !CanEnter(*Now))
		{
			Home_ = MainSystem();
			Connect(Home_);
			Say("The other end closed the connection.", true);
			Draw();
			return;
		}
		System_ = *Now;
	}
	const bool bWasArmed = DeleteArmed_;
	switch (View_)
	{
	case View::Main: KeyMain(K); break;
	case View::Boards: KeyBoards(K); break;
	case View::Messages:
	case View::Mailbox: KeyMessages(K); break;
	case View::Read:
	case View::ReadMail: KeyRead(K); break;
	case View::Online: KeyOnline(K); break;
	case View::Network: KeyNetwork(K); break;
	case View::Manage: KeyManage(K); break;
	case View::Carry: KeyCarry(K); break;
	case View::To:
	case View::Subject:
	case View::SystemName:
	case View::BoardName: KeyField(K); break;
	case View::Body: KeyBody(K); break;
	}
	if (bWasArmed)
	{
		// The second press has to come right after the first.
		DeleteArmed_ = false;
	}
	Draw();
}

void Session::Open(View V)
{
	View_ = V;
	DeleteArmed_ = false;
	if (V == View::Main || V == View::Boards)
	{
		Boards_ = Store_.Boards(User_.Id, System_.Id);
		if (System_.Id == kMainSystem && !Device_.BoardTags.empty())
		{
			std::erase_if(Boards_, [this](const Board& B) {
				return std::find(Device_.BoardTags.begin(), Device_.BoardTags.end(), B.Tag) == Device_.BoardTags.end();
			});
		}
		Selected_ = V == View::Boards ? std::clamp(BoardIndex_, 0, std::max(0, static_cast<int>(Boards_.size()) - 1)) : 0;
	}
	else if (V == View::Messages || V == View::Mailbox)
	{
		Items_ = V == View::Mailbox ? Store_.Mail(User_.Id) : Store_.Messages(User_.Id, Boards_[static_cast<size_t>(BoardIndex_)].Id);
		Selected_ = std::clamp(ItemIndex_, 0, std::max(0, static_cast<int>(Items_.size()) - 1));
	}
	else if (V == View::Network)
	{
		Systems_ = Store_.Systems();
		Systems_.front().Name = Host_.SystemName;
		Selected_ = 0;
	}
	else if (V == View::Manage || V == View::Carry)
	{
		Own_ = OwnSystem();
		OwnBoards_.clear();
		NetworkBoards_.clear();
		if (Own_)
		{
			OwnBoards_ = Store_.Boards(User_.Id, Own_->Id);
			std::erase_if(OwnBoards_, [this](const Board& B) { return B.SystemId != Own_->Id; });
			NetworkBoards_ = Store_.NetworkBoards(Own_->Id);
		}
		const size_t Count = V == View::Carry ? NetworkBoards_.size() : 4 + OwnBoards_.size();
		Selected_ = std::clamp(Selected_, 0, std::max(0, static_cast<int>(Count) - 1));
	}
	else
	{
		Selected_ = 0;
	}
}

bool Session::MoveSelection(char32_t K, int Count)
{
	const int Last = std::max(0, Count - 1);
	switch (K)
	{
	case key::Up: Selected_ = std::max(0, Selected_ - 1); return true;
	case key::Down: Selected_ = std::min(Last, Selected_ + 1); return true;
	case key::PageUp: Selected_ = std::max(0, Selected_ - ListRows()); return true;
	case key::PageDown: Selected_ = std::min(Last, Selected_ + ListRows()); return true;
	case key::Home: Selected_ = 0; return true;
	case key::End: Selected_ = Last; return true;
	default: return false;
	}
}

std::vector<Session::MenuItem> Session::Menu()
{
	int Unread = 0;
	for (const Board& B : Boards_)
	{
		Unread += B.Unread;
	}
	std::vector<MenuItem> Items{{U'b', "Message boards", Unread}};
	if (Device_.HasMail)
	{
		Items.push_back({U'm', "Private mail", Store_.UnreadMail(User_.Id)});
	}
	if (Host_.GroupSystems && Device_.HasNetwork)
	{
		Items.push_back({U'n', "Network", 0});
		if (Host_.UserGroup.Leader && !Host_.UserGroup.Key.empty())
		{
			Items.push_back({U'r', "Run the " + Host_.UserGroup.Name + " board", 0});
		}
	}
	Items.push_back({U'o', "Who is online", 0});
	if (System_.Id != Home_.Id)
	{
		Items.push_back({U'h', "Hang up", 0});
	}
	Items.push_back({U'q', "Log off", 0});
	return Items;
}

void Session::KeyMain(char32_t K)
{
	const std::vector<MenuItem> Items = Menu();
	if (MoveSelection(K, static_cast<int>(Items.size())))
	{
		return;
	}
	if (K == key::Escape)
	{
		Closed_ = true;
		return;
	}
	Selected_ = std::min(Selected_, static_cast<int>(Items.size()) - 1);
	const char32_t Choice = K == key::Enter ? Items[static_cast<size_t>(Selected_)].Key : Lower(K);
	if (std::none_of(Items.begin(), Items.end(), [Choice](const MenuItem& Item) { return Item.Key == Choice; }))
	{
		return;
	}
	switch (Choice)
	{
	case U'b':
		BoardIndex_ = 0;
		Open(View::Boards);
		break;
	case U'm':
		ItemIndex_ = 0;
		Open(View::Mailbox);
		break;
	case U'n': Open(View::Network); break;
	case U'r':
		Selected_ = 0;
		Open(View::Manage);
		break;
	case U'o': Open(View::Online); break;
	case U'h':
		Connect(Home_);
		Say("Disconnected.");
		break;
	default: Closed_ = true; break;
	}
}

void Session::KeyNetwork(char32_t K)
{
	if (MoveSelection(K, static_cast<int>(Systems_.size())))
	{
		return;
	}
	if (K == key::Escape || Lower(K) == U'q')
	{
		Open(View::Main);
	}
	else if (K == key::Enter)
	{
		// As it is now, not when the list was made.
		const int64_t Id = Systems_[static_cast<size_t>(Selected_)].Id;
		const auto S = Id == kMainSystem ? std::optional<System>(MainSystem()) : Store_.GetSystem(Id);
		if (!S || !CanEnter(*S))
		{
			Say(S ? "That board is for members only." : "No answer.", true);
			return;
		}
		Connect(*S);
		Say("Connected to " + S->Name + ".");
	}
}

void Session::KeyManage(char32_t K)
{
	if (MoveSelection(K, Own_ ? 4 + static_cast<int>(OwnBoards_.size()) : 1))
	{
		return;
	}
	if (K == key::Escape || Lower(K) == U'q')
	{
		Open(View::Main);
		return;
	}
	if (!Own_)
	{
		if (K == key::Enter)
		{
			NameText_ = Decode(Host_.UserGroup.Name).substr(0, 24);
			View_ = View::SystemName;
		}
		return;
	}
	if (Selected_ < 4)
	{
		if (K != key::Enter)
		{
			return;
		}
		if (Selected_ == 0)
		{
			NameText_ = Decode(Own_->Name);
			View_ = View::SystemName;
		}
		else if (Selected_ == 1)
		{
			Store_.UpdateSystem(Own_->Id, Own_->Name, static_cast<Visitors>((static_cast<int>(Own_->Access) + 1) % 3));
			Open(View::Manage);
		}
		else if (Selected_ == 2)
		{
			if (static_cast<int>(OwnBoards_.size()) >= Host_.MaxGroupBoards)
			{
				Say("You have as many boards as you can.", true);
				return;
			}
			NameText_.clear();
			View_ = View::BoardName;
		}
		else
		{
			Selected_ = 0;
			Open(View::Carry);
		}
		return;
	}
	const Board B = OwnBoards_[static_cast<size_t>(Selected_ - 4)];
	switch (Lower(K))
	{
	case U's':
		Store_.UpdateBoard(B.Id, !B.Shared, B.ReadOnly);
		Open(View::Manage);
		Say(B.Shared ? "Other boards can no longer carry it." : "Any board on the network can carry it now.");
		break;
	case U'r':
		Store_.UpdateBoard(B.Id, B.Shared, !B.ReadOnly);
		Open(View::Manage);
		break;
	case U'd':
		if (!DeleteArmed_)
		{
			DeleteArmed_ = true;
			Say("Press D again to delete it and its messages for good.");
			return;
		}
		Store_.DeleteBoard(B.Id);
		Open(View::Manage);
		Say("Deleted.");
		break;
	default: break;
	}
}

void Session::KeyCarry(char32_t K)
{
	if (MoveSelection(K, static_cast<int>(NetworkBoards_.size())))
	{
		return;
	}
	if (K == key::Escape || Lower(K) == U'q' || !Own_)
	{
		Selected_ = 3;
		Open(View::Manage);
	}
	else if (K == key::Enter && !NetworkBoards_.empty())
	{
		const Board& B = NetworkBoards_[static_cast<size_t>(Selected_)];
		Store_.SetCarried(Own_->Id, B.Id, !B.Carried);
		Open(View::Carry);
	}
}

void Session::NameEntered(const std::string& Name)
{
	if (View_ == View::BoardName)
	{
		const bool bAdded = Own_ && Store_.AddBoard(Own_->Id, Name) != 0;
		Open(View::Manage);
		Say(bAdded ? "Added." : "Unable to add it.", !bAdded);
		return;
	}
	// Ask again, in case the group's board was started or deleted meanwhile.
	Own_ = OwnSystem();
	const bool bNew = !Own_;
	if (bNew)
	{
		const int64_t Id = Store_.CreateSystem(Host_.UserGroup.Key, Name);
		if (Id != 0)
		{
			Store_.AddBoard(Id, "General");
		}
		Own_ = OwnSystem();
	}
	if (!Own_ || (!bNew && !Store_.UpdateSystem(Own_->Id, Name, Own_->Access)))
	{
		Say("Another board has that name.", true);
		return;
	}
	Open(View::Manage);
	Say(bNew ? "Your board is on the network, for members only." : "Renamed.");
}

void Session::KeyBoards(char32_t K)
{
	if (MoveSelection(K, static_cast<int>(Boards_.size())))
	{
		return;
	}
	if (K == key::Escape || Lower(K) == U'q')
	{
		Open(View::Main);
	}
	else if (K == key::Enter && !Boards_.empty())
	{
		BoardIndex_ = Selected_;
		ItemIndex_ = 0;
		Open(View::Messages);
	}
}

void Session::KeyMessages(char32_t K)
{
	const bool bMail = View_ == View::Mailbox;
	if (MoveSelection(K, static_cast<int>(Items_.size())))
	{
		return;
	}
	if (K == key::Escape || Lower(K) == U'q')
	{
		Open(bMail ? View::Main : View::Boards);
	}
	else if (K == key::Enter && !Items_.empty())
	{
		OpenItem(Selected_);
	}
	else if (Lower(K) == U'n')
	{
		// The list is newest first, so the oldest unread one is the last.
		for (int i = static_cast<int>(Items_.size()) - 1; i >= 0; --i)
		{
			if (Items_[static_cast<size_t>(i)].Unread)
			{
				OpenItem(i);
				return;
			}
		}
		Say("Nothing new.");
	}
	else if (Lower(K) == (bMail ? U'w' : U'p'))
	{
		To_ = User{};
		SubjectText_.clear();
		Compose(bMail, View_);
	}
}

void Session::OpenItem(int Index)
{
	const bool bMail = View_ == View::Mailbox || View_ == View::ReadMail;
	if (!bMail && !FreshBoard())
	{
		Open(View::Boards);
		Say("That board is no longer here.", true);
		return;
	}
	const int64_t Id = Items_[static_cast<size_t>(Index)].Id;
	auto Found = bMail ? Store_.ReadMail(User_.Id, Id) : Store_.Read(User_.Id, Id);
	if (!Found)
	{
		Say("That message has been deleted.", true);
		return;
	}
	Current_ = std::move(*Found);
	Items_[static_cast<size_t>(Index)].Unread = false;
	ItemIndex_ = Index;
	Scroll_ = 0;
	View_ = bMail ? View::ReadMail : View::Read;
}

void Session::KeyRead(char32_t K)
{
	const bool bMail = View_ == View::ReadMail;
	const View ListView = bMail ? View::Mailbox : View::Messages;
	const bool bMine = Current_.AuthorId == User_.Id;
	switch (Lower(K))
	{
	case key::Up: --Scroll_; return;
	case key::Down: ++Scroll_; return;
	case key::PageUp: Scroll_ -= ListRows() - 3; return;
	case key::PageDown: Scroll_ += ListRows() - 3; return;
	case key::Escape:
	case U'q': Open(ListView); return;
	// The list is newest first, so the next message is the one before it.
	case key::Right:
	case U'n':
		if (ItemIndex_ > 0) { OpenItem(ItemIndex_ - 1); } else { Say("That was the newest."); }
		return;
	case key::Left:
	case U'p':
		if (ItemIndex_ + 1 < static_cast<int>(Items_.size())) { OpenItem(ItemIndex_ + 1); } else { Say("That was the oldest."); }
		return;
	case U'r':
	case U'm':
		if (Lower(K) == U'm' && (bMail || !Device_.HasMail))
		{
			return;
		}
		{
			const std::string Subject = Current_.Subject.starts_with("Re: ") ? Current_.Subject : "Re: " + Current_.Subject;
			SubjectText_ = Decode(Subject).substr(0, static_cast<size_t>(Host_.MaxSubject));
			To_ = User{Current_.AuthorId, Current_.Author};
			Compose(bMail || Lower(K) == U'm', View_);
		}
		return;
	case U'b':
		if (bMine)
		{
			Say("You can't block yourself.", true);
			return;
		}
		{
			const bool bBlock = !Store_.IsBlocked(User_.Id, Current_.AuthorId);
			Store_.SetBlocked(User_.Id, Current_.AuthorId, bBlock);
			Say(Current_.Author + (bBlock ? " is blocked. Press B again to undo." : " is no longer blocked."));
		}
		return;
	case U'd':
		if (!bMail && !bMine && !CanDelete(Boards_[static_cast<size_t>(BoardIndex_)]))
		{
			Say("You can only delete your own messages.", true);
		}
		else if (!DeleteArmed_)
		{
			DeleteArmed_ = true;
			Say("Press D again to delete this for good.");
			// Key() clears this after the next key.
		}
		else
		{
			const bool bDeleted = bMail ? Store_.DeleteMail(User_.Id, Current_.Id) : Store_.DeleteMessage(Current_.Id);
			Open(ListView);
			Say(bDeleted ? "Deleted." : "Unable to delete it.", !bDeleted);
		}
		return;
	default: return;
	}
}

void Session::KeyOnline(char32_t K)
{
	if (K == key::Escape || K == key::Enter || Lower(K) == U'q')
	{
		Open(View::Main);
	}
}

void Session::Compose(bool bMail, View Back)
{
	if (const auto B = bMail ? std::nullopt : FreshBoard(); !bMail && (!B || !CanPost(*B)))
	{
		Say(!B ? "That board is no longer here." : B->ReadOnly ? "Only moderators can post here." : "Visitors can only read here.", true);
		return;
	}
	WritingMail_ = bMail;
	WriteBack_ = Back;
	ToText_.clear();
	BodyText_.clear();
	Cursor_ = 0;
	// A reply already has who it is to, and what it is about.
	View_ = bMail && To_.Id == 0 ? View::To : SubjectText_.empty() ? View::Subject : View::Body;
}

void Session::KeyField(char32_t K)
{
	const bool bTo = View_ == View::To;
	const bool bName = View_ == View::SystemName || View_ == View::BoardName;
	std::u32string& Field = bName ? NameText_ : bTo ? ToText_ : SubjectText_;
	const int Max = bName ? 24 : bTo ? 40 : Host_.MaxSubject;
	if (K == key::Escape)
	{
		Open(bName ? View::Manage : WriteBack_ == View::Read ? View::Messages : WriteBack_ == View::ReadMail ? View::Mailbox : WriteBack_);
		Say("Cancelled.");
	}
	else if (K == key::Back)
	{
		if (!Field.empty())
		{
			Field.pop_back();
		}
	}
	else if (K == key::Enter)
	{
		const std::string Text = Trim(Encode(Field));
		if (Text.empty())
		{
			Say(bName ? "Type a name." : bTo ? "Type a player's name, or their number such as #12." : "Type a subject.", true);
			return;
		}
		if (bName)
		{
			const std::string Name = Trim(Host_.Filter(Text));
			if (Name.empty())
			{
				Say("Choose another name.", true);
				return;
			}
			NameEntered(Name);
			return;
		}
		if (!bTo)
		{
			View_ = View::Body;
			return;
		}
		const std::vector<User> Found = Store_.FindUsers(Text);
		if (Found.empty())
		{
			Say("No player by that name has used the board.", true);
		}
		else if (Found.size() > 1)
		{
			std::string Numbers;
			for (size_t i = 0; i < Found.size() && i < 6; ++i)
			{
				Numbers += " #" + std::to_string(Found[i].Id);
			}
			Say("More than one. Type a number:" + Numbers, true);
		}
		else
		{
			To_ = Found.front();
			View_ = SubjectText_.empty() ? View::Subject : View::Body;
		}
	}
	// # and @ start the numbers of players and boards, so a name can't have them.
	else if (IsText(K) && static_cast<int>(Field.size()) < Max && !(bName && (K == U'#' || K == U'@')))
	{
		Field += K;
	}
}

std::vector<Session::Line> Session::Wrap(const std::u32string& Text, int Width)
{
	std::vector<Line> Lines;
	size_t Start = 0;
	size_t LastSpace = std::u32string::npos;
	for (size_t i = 0; i < Text.size(); ++i)
	{
		if (Text[i] == U'\n')
		{
			Lines.push_back({Start, i});
			Start = i + 1;
			LastSpace = std::u32string::npos;
			continue;
		}
		if (i - Start >= static_cast<size_t>(Width) && Text[i] != U' ')
		{
			// Break after the last space, or in the middle of a word that is too long for a line.
			const size_t Next = LastSpace == std::u32string::npos ? i : LastSpace + 1;
			Lines.push_back({Start, Next});
			Start = Next;
			LastSpace = std::u32string::npos;
		}
		if (Text[i] == U' ')
		{
			LastSpace = i;
		}
	}
	Lines.push_back({Start, Text.size()});
	return Lines;
}

size_t Session::LineAt(const std::vector<Line>& Lines, size_t Cursor)
{
	size_t Found = 0;
	for (size_t i = 0; i < Lines.size() && Lines[i].Start <= Cursor; ++i)
	{
		Found = i;
	}
	return Found;
}

void Session::KeyBody(char32_t K)
{
	const auto Lines = Wrap(BodyText_, Screen_.Columns() - 1);
	const size_t Row = LineAt(Lines, Cursor_);
	// Where a line's text ends: before the space it was wrapped at.
	const auto LastColumn = [&Lines](size_t R) { return Lines[R].End - (R + 1 < Lines.size() && Lines[R].End == Lines[R + 1].Start ? 1 : 0); };
	const auto MoveTo = [&](size_t R) { Cursor_ = std::min(Lines[R].Start + (Cursor_ - Lines[Row].Start), LastColumn(R)); };
	switch (K)
	{
	case key::Escape:
		if (!BodyText_.empty() && !DeleteArmed_)
		{
			DeleteArmed_ = true;
			Say("Press Esc again to throw this away.");
			return;
		}
		Open(WriteBack_ == View::Read ? View::Messages : WriteBack_ == View::ReadMail ? View::Mailbox : WriteBack_);
		Say("Cancelled.");
		return;
	case key::Send: Finish(); return;
	case key::Left: Cursor_ -= Cursor_ > 0 ? 1 : 0; return;
	case key::Right: Cursor_ += Cursor_ < BodyText_.size() ? 1 : 0; return;
	case key::Up: if (Row > 0) { MoveTo(Row - 1); } return;
	case key::Down: if (Row + 1 < Lines.size()) { MoveTo(Row + 1); } return;
	case key::Home: Cursor_ = Lines[Row].Start; return;
	case key::End: Cursor_ = LastColumn(Row); return;
	case key::Back:
		if (Cursor_ > 0)
		{
			BodyText_.erase(--Cursor_, 1);
		}
		return;
	case key::Delete:
		if (Cursor_ < BodyText_.size())
		{
			BodyText_.erase(Cursor_, 1);
		}
		return;
	default: break;
	}
	if (K != key::Enter && !IsText(K))
	{
		return;
	}
	if (static_cast<int>(BodyText_.size()) >= Host_.MaxBody)
	{
		Say("That is as long as a message can be.", true);
		return;
	}
	BodyText_.insert(Cursor_++, 1, K == key::Enter ? U'\n' : K);
}

void Session::Finish()
{
	const std::string Body = Trim(Encode(BodyText_));
	if (Body.empty())
	{
		Say("There is nothing to send yet.", true);
		return;
	}
	if (const std::string Refusal = Host_.WriteRefusal(); !Refusal.empty())
	{
		// Stay here, so the text isn't lost.
		Say(Refusal, true);
		return;
	}
	if (const auto B = WritingMail_ ? std::nullopt : FreshBoard(); !WritingMail_ && (!B || !CanPost(*B)))
	{
		Say("You can no longer post here.", true);
		return;
	}
	const std::string Subject = Host_.Filter(Trim(Encode(SubjectText_)));
	const std::string Filtered = Host_.Filter(Body);
	const int64_t BoardId = WritingMail_ ? 0 : Boards_[static_cast<size_t>(BoardIndex_)].Id;
	const int64_t ToId = WritingMail_ ? To_.Id : 0;
	const bool bSent = WritingMail_ ? Store_.SendMail(User_.Id, ToId, Subject, Filtered) : Store_.Post(User_.Id, BoardId, Subject, Filtered);
	if (!bSent)
	{
		Say(WritingMail_ ? "That player is not accepting your mail." : "Unable to post that.", true);
		return;
	}
	ItemIndex_ = 0;
	Open(WritingMail_ ? (WriteBack_ == View::Read ? View::Messages : View::Mailbox) : View::Messages);
	Say(WritingMail_ ? "Sent to " + NameAndNumber(To_.Name, To_.Id) + "." : "Posted.");
	Host_.Written(ToId, BoardId);
}

// ---------------------------------------------------------------------------------------------- Drawing

int Session::ListTop(int Selected, int Count) const
{
	const int Rows = ListRows();
	return std::clamp(Selected - Rows / 2, 0, std::max(0, Count - Rows));
}

void Session::Draw()
{
	Screen_.Clear();
	Help_.clear();
	Screen_.Fill(0, kBar);
	const std::string Who = NameAndNumber(User_.Name, User_.Id);
	const int WhoWidth = static_cast<int>(Decode(Who).size());
	const int WhoX = std::max(Screen_.Columns() / 2, Screen_.Columns() - WhoWidth - 1);
	Screen_.Put(1, 0, System_.Id == kMainSystem ? Host_.SystemName : System_.Name + " @" + std::to_string(System_.Id), kBar, WhoX - 2);
	Screen_.Put(WhoX, 0, Who, kBar);
	switch (View_)
	{
	case View::Main: DrawMain(); break;
	case View::Boards: DrawBoards(); break;
	case View::Messages:
	case View::Mailbox: DrawMessages(); break;
	case View::Read:
	case View::ReadMail: DrawRead(); break;
	case View::Online: DrawOnline(); break;
	case View::Network: DrawNetwork(); break;
	case View::Manage: DrawManage(); break;
	case View::Carry: DrawCarry(); break;
	case View::To:
	case View::Subject:
	case View::SystemName:
	case View::BoardName: DrawField(); break;
	case View::Body: DrawBody(); break;
	}
	Screen_.Put(1, Screen_.Rows() - 2, Status_, Attr(StatusIsError_ ? color::LightRed : color::LightGreen));
	Screen_.Fill(Screen_.Rows() - 1, kBar);
	Screen_.Put(1, Screen_.Rows() - 1, Help_, kBar);
}

void Session::DrawRow(int Y, bool bSelected, const std::string& Left, const std::string& Right, uint8_t LeftAttr)
{
	if (bSelected)
	{
		Screen_.Fill(Y, kSelected);
	}
	const int Middle = std::min(28, Screen_.Columns() / 2 + 4);
	Screen_.Put(1, Y, Left, bSelected ? kSelected : LeftAttr, Middle - 2);
	Screen_.Put(Middle, Y, Right, bSelected ? kSelected : kNormal);
}

void Session::DrawNetwork()
{
	Screen_.Put(1, 1, "Boards on the network", kLabel);
	const int Count = static_cast<int>(Systems_.size());
	const int Top = ListTop(Selected_, Count);
	for (int i = Top; i < Count && i < Top + ListRows(); ++i)
	{
		const System& S = Systems_[static_cast<size_t>(i)];
		const std::string Access = S.Id == System_.Id ? "connected" : S.Id == kMainSystem ? "everyone" : IsMember(S) ? "yours"
			: S.Access == Visitors::None ? "members only" : S.Access == Visitors::Read ? "visitors read" : "visitors post";
		DrawRow(FirstRow() + i - Top, i == Selected_, "@" + std::to_string(S.Id) + " " + S.Name, Access, CanEnter(S) ? kBright : kDim);
	}
	Help_ = "Enter:Connect  Q:Back";
}

void Session::DrawManage()
{
	Screen_.Put(1, 1, "Run the " + Host_.UserGroup.Name + " board", kLabel);
	if (!Own_)
	{
		DrawRow(FirstRow(), true, "Start a board", "", kBright);
		Help_ = "Enter:Start  Q:Back";
		return;
	}
	static const char* Access[] = {"may not enter", "may read", "may read and post"};
	const int Count = 4 + static_cast<int>(OwnBoards_.size());
	const int Top = ListTop(Selected_, Count);
	for (int i = Top; i < Count && i < Top + ListRows(); ++i)
	{
		const int Y = FirstRow() + i - Top;
		const bool bSelected = i == Selected_;
		switch (i)
		{
		case 0: DrawRow(Y, bSelected, "Name", Own_->Name, kNormal); break;
		case 1: DrawRow(Y, bSelected, "Visitors", Access[static_cast<int>(Own_->Access)], kNormal); break;
		case 2: DrawRow(Y, bSelected, "Add a board", "", kNormal); break;
		case 3: DrawRow(Y, bSelected, "Network boards", std::to_string(NetworkBoards_.size()) + " on offer", kNormal); break;
		default:
		{
			const Board& B = OwnBoards_[static_cast<size_t>(i - 4)];
			DrawRow(Y, bSelected, B.Name, std::string(B.Shared ? "shared" : "not shared") + (B.ReadOnly ? ", you post" : ""), kBright);
		}
		}
	}
	Help_ = Selected_ < 4 ? "Enter:Change  Q:Back" : "S:Share R:Read-only D:Delete Q:Back";
}

void Session::DrawCarry()
{
	Screen_.Put(1, 1, "Network boards to carry on yours", kLabel);
	const int Count = static_cast<int>(NetworkBoards_.size());
	if (Count == 0)
	{
		Screen_.Put(2, FirstRow() + 1, "Nobody else shares a board yet.", kNormal);
	}
	const int Top = ListTop(Selected_, Count);
	for (int i = Top; i < Count && i < Top + ListRows(); ++i)
	{
		const Board& B = NetworkBoards_[static_cast<size_t>(i)];
		DrawRow(FirstRow() + i - Top, i == Selected_, (B.Carried ? "[x] " : "[ ] ") + B.Name, "from " + B.SystemName, B.Carried ? kBright : kNormal);
	}
	Help_ = "Enter:Carry or drop  Q:Back";
}

void Session::DrawMain()
{
	const std::vector<MenuItem> Items = Menu();
	const int Left = std::max(2, Screen_.Columns() / 2 - 16);
	int Y = FirstRow();
	if (Screen_.Rows() >= 18)
	{
		Y = std::max(FirstRow(), Screen_.Rows() / 2 - 7);
		Screen_.Put(Left, Y, System_.Name, kBright);
		Screen_.Put(Left, Y + 1, Device_.Name, kDim);
		Screen_.Put(Left, Y + 2, std::string(32, '-'), kDim, Screen_.Columns() - Left * 2);
		Y += 4;
	}
	for (size_t i = 0; i < Items.size(); ++i)
	{
		const bool bSelected = static_cast<int>(i) == Selected_;
		const std::u32string Letter(1, Items[i].Key - 32);
		int X = Screen_.Put(Left, Y, U" " + Letter + U" ", bSelected ? kSelected : kLabel);
		X = Screen_.Put(X, Y, " " + Items[i].Text + " ", bSelected ? kSelected : kNormal);
		if (Items[i].New > 0)
		{
			Screen_.Put(X + 1, Y, std::to_string(Items[i].New) + " new", kNew);
		}
		++Y;
	}
	if (!Host_.Notice.empty())
	{
		const std::u32string Notice = Decode(Host_.Notice);
		++Y;
		for (const Line& L : Wrap(Notice, Screen_.Columns() - 4))
		{
			if (Y < Screen_.Rows() - 2)
			{
				Screen_.Put(2, Y++, Notice.substr(L.Start, L.End - L.Start), Attr(color::LightRed));
			}
		}
	}
	Help_ = "Arrows Enter or a letter  Esc:Leave";
}

void Session::DrawBoards()
{
	const int W = Screen_.Columns();
	const int Count = static_cast<int>(Boards_.size());
	if (Count == 0)
	{
		Screen_.Put(2, FirstRow(), "There are no boards here.", kNormal);
	}
	const int Top = ListTop(Selected_, Count);
	const int NameWidth = std::min(24, W - 14);
	for (int i = Top; i < Count && i < Top + ListRows(); ++i)
	{
		const Board& B = Boards_[static_cast<size_t>(i)];
		const int Y = FirstRow() + i - Top;
		const bool bSelected = i == Selected_;
		if (bSelected)
		{
			Screen_.Fill(Y, kSelected);
		}
		const bool bFromNetwork = B.SystemId != System_.Id;
		Screen_.Put(1, Y, B.Name, bSelected ? kSelected : bFromNetwork ? kLabel : kBright, NameWidth);
		const std::string New = B.Unread > 0 ? std::to_string(B.Unread) + " new" : std::to_string(B.Messages);
		Screen_.Put(NameWidth + 3, Y, New, bSelected ? kSelected : B.Unread > 0 ? kNew : kDim, 8);
		if (W >= 60)
		{
			Screen_.Put(NameWidth + 13, Y, bFromNetwork ? "Network board from " + B.SystemName : B.Description, bSelected ? kSelected : kNormal);
		}
	}
	Help_ = "Enter:Open  Q:Back";
}

void Session::DrawMessages()
{
	const bool bMail = View_ == View::Mailbox;
	const int W = Screen_.Columns();
	const int Count = static_cast<int>(Items_.size());
	Screen_.Put(1, 1, bMail ? "Private mail" : Boards_[static_cast<size_t>(BoardIndex_)].Name, kLabel);
	if (Count == 0)
	{
		Screen_.Put(2, FirstRow() + 1, bMail ? "You have no mail." : "Nobody has posted here yet.", kNormal);
	}
	const int Top = ListTop(Selected_, Count);
	const int AuthorWidth = W >= 60 ? 20 : 11;
	for (int i = Top; i < Count && i < Top + ListRows(); ++i)
	{
		const Message& Item = Items_[static_cast<size_t>(i)];
		const int Y = FirstRow() + i - Top;
		const bool bSelected = i == Selected_;
		if (bSelected)
		{
			Screen_.Fill(Y, kSelected);
		}
		Screen_.Put(1, Y, Item.Unread ? "*" : " ", bSelected ? kSelected : kNew);
		Screen_.Put(3, Y, Item.Author, bSelected ? kSelected : kLabel, AuthorWidth);
		const int SubjectX = 4 + AuthorWidth;
		const int DateX = W >= 60 ? W - 17 : W;
		Screen_.Put(SubjectX, Y, Item.Subject, bSelected ? kSelected : Item.Unread ? kBright : kNormal, DateX - SubjectX - 1);
		if (DateX < W)
		{
			Screen_.Put(DateX, Y, Host_.FormatTime(Item.PostedAt), bSelected ? kSelected : kDim, 16);
		}
	}
	Help_ = bMail ? "Enter:Read  N:New  W:Write  Q:Back" : "Enter:Read  N:New  P:Post  Q:Back";
}

void Session::DrawRead()
{
	const bool bMail = View_ == View::ReadMail;
	const int W = Screen_.Columns();
	int X = Screen_.Put(1, 1, "From ", kDim);
	X = Screen_.Put(X, 1, NameAndNumber(Current_.Author, Current_.AuthorId), kLabel, W - 20);
	const std::string When = Host_.FormatTime(Current_.PostedAt);
	const int WhenX = W - 1 - static_cast<int>(Decode(When).size());
	Screen_.Put(WhenX > X ? WhenX : X + 1, 1, When, kDim);
	Screen_.Put(1, 2, Current_.Subject, kBright);

	const std::u32string Text = Decode(Current_.Body);
	const auto Lines = Wrap(Text, W - 2);
	const int Rows = Screen_.Rows() - 6;
	Scroll_ = std::clamp(Scroll_, 0, std::max(0, static_cast<int>(Lines.size()) - Rows));
	for (int i = 0; i < Rows && i + Scroll_ < static_cast<int>(Lines.size()); ++i)
	{
		const Line& L = Lines[static_cast<size_t>(i + Scroll_)];
		Screen_.Put(1, 4 + i, Text.substr(L.Start, L.End - L.Start), kNormal, W - 2);
	}
	if (Status_.empty() && Scroll_ + Rows < static_cast<int>(Lines.size()))
	{
		Say("More below.");
	}
	Help_ = W >= 60 ? (bMail ? "N:Newer  P:Older  R:Reply  D:Delete  B:Block  Q:Back" : "N:Newer  P:Older  R:Reply  M:Mail author  D:Delete  B:Block  Q:Back")
					: (bMail ? "N P  R:Reply D:Del B:Block Q:Back" : "N P R:Reply M:Mail D:Del B:Block Q");
}

void Session::DrawOnline()
{
	Screen_.Put(1, 1, "Using the board now", kLabel);
	int Y = FirstRow() + 1;
	for (const User& U : Host_.Online())
	{
		if (Y >= Screen_.Rows() - 2)
		{
			break;
		}
		Screen_.Put(2, Y++, NameAndNumber(U.Name, U.Id), U.Id == User_.Id ? kBright : kNormal);
	}
	Help_ = "Q:Back";
}

void Session::DrawField()
{
	const bool bTo = View_ == View::To;
	const bool bName = View_ == View::SystemName || View_ == View::BoardName;
	Screen_.Put(1, 1, bName ? "Run the " + Host_.UserGroup.Name + " board" : WritingMail_ ? "Write private mail" : "Post to " + Boards_[static_cast<size_t>(BoardIndex_)].Name, kLabel);
	Screen_.Put(1, 3, View_ == View::SystemName ? "Name of your board on the network:" : bName ? "Name of the new board:" : bTo ? "To (name, or a number such as #12):" : "Subject:", kNormal);
	const std::u32string& Field = bName ? NameText_ : bTo ? ToText_ : SubjectText_;
	// Keep the end of the text in view.
	const size_t Width = static_cast<size_t>(Screen_.Columns() - 3);
	const size_t Start = Field.size() > Width ? Field.size() - Width : 0;
	Screen_.CursorX = Screen_.Put(1, 4, Field.substr(Start), kBright);
	Screen_.CursorY = 4;
	Help_ = "Enter:Next  Esc:Cancel";
}

void Session::DrawBody()
{
	const std::string Where = WritingMail_ ? "To " + NameAndNumber(To_.Name, To_.Id) : "Post to " + Boards_[static_cast<size_t>(BoardIndex_)].Name;
	Screen_.Put(1, 1, Where, kLabel);
	Screen_.Put(1, 2, SubjectText_, kBright);
	const auto Lines = Wrap(BodyText_, Screen_.Columns() - 1);
	const int Rows = Screen_.Rows() - 6;
	const int CursorRow = static_cast<int>(LineAt(Lines, Cursor_));
	const int Top = std::max(0, CursorRow - Rows + 1);
	for (int i = 0; i < Rows && i + Top < static_cast<int>(Lines.size()); ++i)
	{
		const Line& L = Lines[static_cast<size_t>(i + Top)];
		Screen_.Put(0, 4 + i, BodyText_.substr(L.Start, L.End - L.Start), kNormal);
	}
	Screen_.CursorX = std::min(Screen_.Columns() - 1, static_cast<int>(Cursor_ - Lines[static_cast<size_t>(CursorRow)].Start));
	Screen_.CursorY = 4 + CursorRow - Top;
	Help_ = "F2:Send  Esc:Cancel";
}

} // namespace bbs
