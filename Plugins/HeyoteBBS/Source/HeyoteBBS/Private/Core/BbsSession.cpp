// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#include "BbsCore.h"
#include "BbsText.h"

#include <algorithm>
#include <iterator>
#include <utility>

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

static char32_t Lower(char32_t C)
{
	return C >= U'A' && C <= U'Z' ? C + 32 : C;
}

static std::u32string Lowered(std::u32string Text)
{
	std::transform(Text.begin(), Text.end(), Text.begin(), Lower);
	return Text;
}

static std::string Trim(const std::string& S)
{
	const auto Start = S.find_first_not_of(" \n");
	return Start == std::string::npos ? std::string() : S.substr(Start, S.find_last_not_of(" \n") - Start + 1);
}

// Without the empty lines around it. Spaces before the first word stay, as a picture may start with some.
static std::string TrimLines(const std::string& S)
{
	const auto Start = S.find_first_not_of(" \n");
	if (Start == std::string::npos)
	{
		return std::string();
	}
	const auto Break = S.rfind('\n', Start);
	const size_t From = Break == std::string::npos ? 0 : Break + 1;
	return S.substr(From, S.find_last_not_of(" \n") - From + 1);
}

// The WordStar keys that do what another key does.
static char32_t FromWordStar(char32_t K)
{
	switch (K)
	{
	case key::Ctrl('s'): return key::Left;
	case key::Ctrl('d'): return key::Right;
	case key::Ctrl('e'): return key::Up;
	case key::Ctrl('x'): return key::Down;
	case key::Ctrl('r'): return key::PageUp;
	case key::Ctrl('c'): return key::PageDown;
	case key::Ctrl('g'): return key::Delete;
	case key::Ctrl('h'): return key::Back;
	case key::Ctrl('m'): return key::Enter;
	case key::Ctrl('v'): return key::Insert;
	case key::Ctrl('j'): return key::Help;
	default: return K;
	}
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

// The lines above the boards on the screen for running a group's system.
static constexpr int kManageRows = 7;

struct RightInfo
{
	int Bit;
	const char* Short;
	const char* Text;
};
static constexpr int kRightCount = 5;
static constexpr RightInfo kRights[kRightCount] = {
	{right::Moderate, "moderate", "Delete and pin messages"},
	{right::Announce, "announce", "Post on read-only boards"},
	{right::Boards, "boards", "Add, share and delete boards"},
	{right::Settings, "settings", "Change the name and visitors"},
	{right::Members, "members", "Give members rights"},
};

Session::Session(Store& InStore, Host InHost, User InUser, Device InDevice)
	: Store_(InStore), Host_(std::move(InHost)), User_(std::move(InUser)), Device_(std::move(InDevice)),
	  Screen_(Device_.Columns, Device_.Rows)
{
	if (Host_.GroupSystems)
	{
		Store_.SetGroup(User_.Id, Host_.UserGroup);
	}
	System_ = Home_ = MainSystem();
	if (!Device_.HomeGroup.empty())
	{
		const auto S = Store_.SystemOfGroup(Device_.HomeGroup);
		if (S && CanEnter(*S))
		{
			System_ = Home_ = *S;
		}
		else if (S)
		{
			// The sign on the device has another name, so say why.
			Say(F("{0} is for members only. This is {1}.", {S->Name, Host_.SystemName}), true);
		}
		else if (Host_.UserGroup.Leader && Host_.UserGroup.Key == Device_.HomeGroup)
		{
			Say(F("The {0} have no board yet. Press R to start one.", {Host_.UserGroup.Name}));
		}
	}
	Connect(System_);
	Zone_ = Store_.TimeZone(User_.Id);
	if (Host_.Languages)
	{
		const std::string Own = Store_.Language(User_.Id);
		const std::string& Code = Own.empty() ? Host_.GameLanguage : Own;
		const auto Found = std::find_if(Host_.Languages->begin(), Host_.Languages->end(), [&Code](const Language& L) { return L.Code == Code; });
		Language_ = Found == Host_.Languages->end() ? nullptr : &*Found;
	}
	if (Host_.AskZone && !Store_.ZoneAsked(User_.Id))
	{
		NameText_.clear();
		ZoneFirst_ = true;
		View_ = View::Zone;
	}
	else
	{
		ShowFirst();
	}
	Draw();
}

void Session::ShowNewsFirst()
{
	// The notice can be a warning, which is on the main menu.
	if (!Host_.NewsFirst || !Host_.Notice.empty())
	{
		return;
	}
	FindNews();
	if (!News_.empty())
	{
		View_ = View::News;
		NewsFirst_ = true;
	}
}

std::string Session::T(const std::string& Text) const
{
	return Language_ ? Language_->Get(Text) : Text;
}

std::string Session::F(const std::string& Text, const std::vector<std::string>& Values) const
{
	return FillIn(T(Text), Values);
}

std::string Session::When(int64_t Time) const
{
	return Host_.FormatTime(Time + Zone_ * 60);
}

void Session::ShowFirst()
{
	if (!ShowUnseen())
	{
		ShowNewsFirst();
	}
}

void Session::ZoneEntered(const std::string& Text)
{
	const auto Minutes = ReadZone(Text);
	if (!Minutes)
	{
		Say(T("That isn't a time zone."), true);
		return;
	}
	Zone_ = *Minutes;
	Store_.SetTimeZone(User_.Id, Zone_);
	if (ZoneFirst_)
	{
		ZoneFirst_ = false;
		Open(View::Main);
		ShowFirst();
	}
	else
	{
		Open(View::Calendar);
	}
	Say(F("Times are in {0} now.", {ZoneName(Zone_)}));
}

bool Session::ShowUnseen()
{
	const int64_t Seen = Store_.SeenAnnouncement(User_.Id);
	const std::vector<Announcement> All = Store_.Announcements();
	// The newest is first, so the oldest is the last.
	const auto Found = std::find_if(All.rbegin(), All.rend(), [Seen](const Announcement& A) { return A.Id > Seen; });
	if (Found == All.rend())
	{
		return false;
	}
	Announcement_ = *Found;
	Scroll_ = 0;
	AnnounceFirst_ = true;
	View_ = View::Announce;
	return true;
}

System Session::MainSystem() const
{
	return System{kMainSystem, Host_.SystemName, std::string(), Visitors::Post};
}

bool Session::CanEnter(const System& S) const
{
	return S.Id == kMainSystem || IsStaff() || (Host_.GroupSystems && (IsMember(S) || S.Access != Visitors::None));
}

bool Session::CanPost(const Board& B)
{
	if (IsStaff())
	{
		return true;
	}
	if (System_.Id != kMainSystem && !IsMember(System_) && System_.Access != Visitors::Post)
	{
		return false;
	}
	return !B.ReadOnly || Has(B.SystemId, right::Announce);
}

bool Session::CanVote() const
{
	// On a board that only some can post to, everyone else can still have a say.
	return System_.Id == kMainSystem || IsMember(System_) || System_.Access == Visitors::Post || IsStaff();
}

bool Session::CanDelete(const Board& B)
{
	return IsStaff() || Has(B.SystemId, right::Moderate);
}

int Session::OwnRights()
{
	if (!Host_.GroupSystems || Host_.UserGroup.Key.empty())
	{
		return 0;
	}
	const auto S = Store_.SystemOfGroup(Host_.UserGroup.Key);
	return !S ? 0 : Host_.UserGroup.Leader ? right::All : Store_.Rights(S->Id, User_.Id);
}

bool Session::Has(int64_t SystemId, int Right)
{
	const auto Own = OwnSystem();
	return Own && Own->Id == SystemId && (OwnRights() & Right) != 0;
}

bool Session::Need(int Right)
{
	if (Own_ && Has(Own_->Id, Right))
	{
		return true;
	}
	Say(T("You don't have the right to do that. Ask your leader."), true);
	return false;
}

std::string Session::RightsRefusal(int Right)
{
	const int Mine = OwnRights();
	if (!Own_ || !Has(Own_->Id, right::Members))
	{
		return T("You don't have the right to do that. Ask your leader.");
	}
	if (Member_.Who.Id == User_.Id)
	{
		return Host_.UserGroup.Leader ? T("You lead, so you have every right.") : T("You can't change your own rights.");
	}
	if (Host_.UserGroup.Leader)
	{
		return std::string();
	}
	// As they are now, not when the list was made.
	if (Member_.Leader || Right == right::Members || (Store_.Rights(Own_->Id, Member_.Who.Id) & right::Members) != 0)
	{
		return T("Only the leader can change that.");
	}
	return (Mine & Right) != 0 ? std::string() : T("You can only give rights that you have.");
}

std::optional<System> Session::OwnSystem()
{
	return OwnRights() != 0 ? Store_.SystemOfGroup(Host_.UserGroup.Key) : std::nullopt;
}

void Session::Connect(const System& S)
{
	System_ = S;
	SawOwn_ = SawOwn_ || IsMember(S);
	Banner_ = F("CONNECT {0}- {1}", {(Device_.Baud > 0 ? std::to_string(Device_.Baud) + " " : std::string()), (S.Id == kMainSystem ? Host_.SystemName : S.Name + " @" + std::to_string(S.Id))});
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
	if (Closed_ || !CheckStanding())
	{
		return;
	}
	if (View_ == View::Main)
	{
		// Lines come and go, such as when the player is given a right. The highlight stays on the same one.
		const auto Items = Menu();
		for (size_t i = 0; i < Items.size(); ++i)
		{
			if (Items[i].Key == MenuKey_)
			{
				Selected_ = static_cast<int>(i);
			}
		}
		Draw();
	}
	else if (View_ == View::Online || View_ == View::Calendar || View_ == View::OneEvent)
	{
		Draw();
	}
	else if (View_ == View::News)
	{
		const int Was = Selected_;
		Open(View::News);
		Selected_ = std::clamp(Was, 0, std::max(0, static_cast<int>(News_.size()) - 1));
		Draw();
	}
	else if (View_ == View::Read && Poll_)
	{
		// Others are voting too.
		Poll_ = Store_.GetPoll(User_.Id, Current_.Id);
		Draw();
	}
}

// Whether it is one line to type in, which KeyField does.
bool Session::IsField(View V)
{
	return V == View::To || V == View::Subject || V == View::SystemName || V == View::BoardName || V == View::FindPlayer || V == View::OfferTo || V == View::ServerBoard ||
		   V == View::OfferItem || V == View::OfferPrice || V == View::FindOffer || V == View::PollQuestion || V == View::PollChoice || V == View::EventTitle ||
		   V == View::EventWhen || V == View::EventPlace || V == View::Find || V == View::Zone;
}

void Session::Key(char32_t K)
{
	if (Closed_)
	{
		return;
	}
	if (K == key::Anchor)
	{
		AnchorNext_ = View_ == View::Body;
		return;
	}
	if (K == key::WordStar || K == key::Modern)
	{
		Say(K == key::WordStar ? T("WordStar keys. F3 changes back.") : T("Modern keys: Ctrl+C, X, V, Z and A. F3 changes back."));
		Draw();
		return;
	}
	K = FromWordStar(K);
	Status_.clear();
	if (const View Was = View_; !CheckStanding() || View_ != Was)
	{
		return;
	}
	if (System_.Id != kMainSystem)
	{
		// Its leader may have closed it to visitors, or it may be gone.
		const auto Now = Store_.GetSystem(System_.Id);
		if (!Now || !CanEnter(*Now))
		{
			Home_ = MainSystem();
			Connect(Home_);
			Say(T("The other end closed the connection."), true);
			Draw();
			return;
		}
		System_ = *Now;
	}
	const bool bWasArmed = DeleteArmed_;
	const bool bReportWasArmed = ReportArmed_;
	const bool bActionWasArmed = ActionArmed_;
	if (IsField(View_))
	{
		KeyField(K);
	}
	else switch (View_)
	{
	case View::Main: KeyMain(K); break;
	case View::News: KeyNews(K); break;
	case View::Announce: KeyAnnounce(K); break;
	case View::Announcements: KeyAnnouncements(K); break;
	case View::Found: KeyFound(K); break;
	case View::Boards: KeyBoards(K); break;
	case View::Messages:
	case View::Mailbox: KeyMessages(K); break;
	case View::Read:
	case View::ReadMail: KeyRead(K); break;
	case View::Online: KeyOnline(K); break;
	case View::Calendar: KeyCalendar(K); break;
	case View::OneEvent: KeyOneEvent(K); break;
	case View::Trade: KeyTrade(K); break;
	case View::OneOffer: KeyOneOffer(K); break;
	case View::Network: KeyNetwork(K); break;
	case View::Manage: KeyManage(K); break;
	case View::Carry: KeyCarry(K); break;
	case View::Members: KeyMembers(K); break;
	case View::Look: KeyLook(K); break;
	case View::Staff: KeyStaff(K); break;
	case View::Reports: KeyReports(K); break;
	case View::OneReport: KeyOneReport(K); break;
	case View::Players: KeyPlayers(K); break;
	case View::OnePlayer: KeyOnePlayer(K); break;
	case View::Log: KeyLog(K); break;
	case View::ServerBoards: KeyServerBoards(K); break;
	case View::Move: KeyMove(K); break;
	case View::GroupBoards: KeyGroupBoards(K); break;
	case View::MemberRights: KeyMemberRights(K); break;
	case View::Body: KeyBody(K); break;
	default: break;
	}
	if (bWasArmed && Prefix_ == 0)
	{
		// The second press has to come right after the first.
		DeleteArmed_ = false;
	}
	ReportArmed_ = ReportArmed_ && !bReportWasArmed;
	ActionArmed_ = ActionArmed_ && !bActionWasArmed;
	Draw();
}

void Session::Open(View V)
{
	// Once they have been anywhere else, it is a screen like any other.
	NewsFirst_ = NewsFirst_ && V == View::News;
	FromFound_ = false;
	View_ = V;
	DeleteArmed_ = ReportArmed_ = ActionArmed_ = false;
	if (V == View::Main || V == View::Boards || V == View::News)
	{
		Boards_ = Store_.Boards(User_.Id, System_.Id);
		if (System_.Id == kMainSystem && !Device_.BoardTags.empty())
		{
			std::erase_if(Boards_, [this](const Board& B) {
				return std::find(Device_.BoardTags.begin(), Device_.BoardTags.end(), B.Tag) == Device_.BoardTags.end();
			});
		}
		Selected_ = V == View::Boards ? std::clamp(BoardIndex_, 0, std::max(0, static_cast<int>(Boards_.size()) - 1)) : 0;
		if (V == View::News)
		{
			FindNews();
		}
	}
	else if (V == View::Messages || V == View::Mailbox)
	{
		Items_ = V == View::Mailbox ? Store_.Mail(User_.Id) : Store_.Messages(User_.Id, Boards_[static_cast<size_t>(BoardIndex_)].Id);
		Selected_ = std::clamp(ItemIndex_, 0, std::max(0, static_cast<int>(Items_.size()) - 1));
	}
	else if (V == View::Announcements)
	{
		Announcements_ = Store_.Announcements();
		Selected_ = std::clamp(Selected_, 0, std::max(0, static_cast<int>(Announcements_.size()) - 1));
	}
	else if (V == View::Found)
	{
		Selected_ = std::clamp(FoundIndex_, 0, std::max(0, static_cast<int>(Found_.size()) - 1));
	}
	else if (V == View::Calendar)
	{
		std::vector<int64_t> Systems{kMainSystem, System_.Id};
		if (const auto Own = Host_.GroupSystems && !Host_.UserGroup.Key.empty() ? Store_.SystemOfGroup(Host_.UserGroup.Key) : std::nullopt)
		{
			Systems.push_back(Own->Id);
		}
		Events_ = Store_.Events(User_.Id, Systems);
		Selected_ = std::clamp(EventIndex_, 0, std::max(0, static_cast<int>(Events_.size()) - 1));
	}
	else if (V == View::Trade)
	{
		ListOffers();
	}
	else if (V == View::Network)
	{
		Systems_ = Store_.Systems();
		if (Systems_.empty())
		{
			// The database can't be read now. There is always the one they are on.
			Systems_.push_back(System_);
		}
		if (Systems_.front().Id == kMainSystem)
		{
			Systems_.front().Name = Host_.SystemName;
		}
		Selected_ = 0;
	}
	else if (V == View::Manage || V == View::Carry)
	{
		Own_ = OwnSystem();
		OwnBoards_.clear();
		NetworkBoards_.clear();
		if (Own_)
		{
			// For nobody, or the messages by players that this one has blocked wouldn't count.
			OwnBoards_ = Store_.Boards(0, Own_->Id);
			std::erase_if(OwnBoards_, [this](const Board& B) { return B.SystemId != Own_->Id; });
			NetworkBoards_ = Store_.NetworkBoards(Own_->Id);
		}
		Moves_ = Moves();
		const size_t Count = V == View::Carry ? NetworkBoards_.size() : Own_ ? kManageRows + OwnBoards_.size() : 1 + Moves_.size();
		Selected_ = std::clamp(Selected_, 0, std::max(0, static_cast<int>(Count) - 1));
	}
	else if (V == View::Look)
	{
		GetLook();
		Selected_ = std::clamp(Selected_, 0, 2);
	}
	else if (V == View::Staff)
	{
		Selected_ = std::clamp(Selected_, 0, Level() >= level::Sysop ? 5 : 2);
	}
	else if (V == View::Reports)
	{
		Reports_ = Store_.Reports();
		Selected_ = std::clamp(Selected_, 0, std::max(0, static_cast<int>(Reports_.size()) - 1));
	}
	else if (V == View::Players)
	{
		Players_ = Store_.Players(PlayerFilter_);
		Selected_ = std::clamp(Selected_, 0, std::max(0, static_cast<int>(Players_.size()) - 1));
	}
	else if (V == View::Move)
	{
		Own_ = OwnSystem();
		Moves_ = Moves();
		Selected_ = std::clamp(Selected_, 0, std::max(0, static_cast<int>(Moves_.size()) - 1));
	}
	else if (V == View::GroupBoards)
	{
		GroupBoards_ = Store_.GroupBoards();
		Selected_ = std::clamp(Selected_, 0, std::max(0, static_cast<int>(GroupBoards_.size()) - 1));
	}
	else if (V == View::ServerBoards)
	{
		ServerBoards_ = Store_.Boards(User_.Id, kMainSystem);
		Selected_ = std::clamp(Selected_, 0, static_cast<int>(ServerBoards_.size()));
	}
	else if (V == View::Log)
	{
		Log_ = Store_.StaffLog();
		Selected_ = 0;
	}
	else if (V == View::Members)
	{
		Own_ = OwnSystem();
		Members_ = Own_ ? Store_.Members(Own_->Id) : std::vector<Member>();
		Selected_ = std::clamp(Selected_, 0, std::max(0, static_cast<int>(Members_.size()) - 1));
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
	std::vector<MenuItem> Items{{U'b', T("Message boards"), Unread}};
	if (Device_.HasMail)
	{
		Items.push_back({U'm', T("Private mail"), Store_.UnreadMail(User_.Id)});
	}
	if (Host_.GroupSystems && Device_.HasNetwork)
	{
		Items.push_back({U'n', T("Network"), 0});
		const std::vector<MoveItem> Waiting = Moves(false);
		const auto Count = [&Waiting](MoveItem::What Kind) { return static_cast<int>(std::count_if(Waiting.begin(), Waiting.end(), [Kind](const MoveItem& M) { return M.Kind == Kind; })); };
		const int New = Count(MoveItem::What::TakeOver) + Count(MoveItem::What::Bring);
		if (New > 0 || (Host_.UserGroup.Leader && !Host_.UserGroup.Key.empty()) || (OwnRights() & (right::Boards | right::Settings | right::Members)) != 0)
		{
			Items.push_back({U'r', F("Run the {0} board", {Host_.UserGroup.Name}), New});
		}
	}
	if (const int Mine = Level(); Mine >= level::Moderator)
	{
		Items.push_back({U's', Mine >= level::Sysop ? T("Sysop menu") : T("Moderate"), Store_.ReportCount()});
		Items.push_back({U'e', T("Look of the terminals"), 0});
	}
	if (Host_.MaxEvents > 0)
	{
		Items.push_back({U'c', T("Calendar"), 0});
	}
	if (Device_.HasTrade && Host_.MaxOffers > 0)
	{
		Items.push_back({U't', T("Trade board"), 0});
	}
	Items.push_back({U'w', T("What's new"), 0});
	if (Level() >= level::Moderator || !Store_.Announcements().empty())
	{
		Items.push_back({U'a', T("Announcements"), 0});
	}
	if (Host_.Languages && !Host_.Languages->empty())
	{
		// In English too, so that it can be found again.
		const std::string Name = Language_ ? Language_->Name : "English";
		Items.push_back({U'l', T("Language") == "Language" ? "Language: " + Name : T("Language") + " (Language): " + Name, 0});
	}
	Items.push_back({U'i', Store_.IsSilent(User_.Id) ? T("Silent mode: on") : T("Silent mode: off"), 0});
	Items.push_back({U'o', T("Who is online"), 0});
	if (System_.Id != Home_.Id)
	{
		Items.push_back({U'h', T("Hang up"), 0});
	}
	Items.push_back({U'q', T("Log off"), 0});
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
	case U'c':
		EventIndex_ = 0;
		Open(View::Calendar);
		break;
	case U't':
		OfferIndex_ = 0;
		Show_ = Show::All;
		OfferFilter_.clear();
		Open(View::Trade);
		break;
	case U'l':
		if (Host_.Languages && !Host_.Languages->empty())
		{
			// Each press is the next one, with English after the last.
			const std::vector<Language>& All = *Host_.Languages;
			const size_t Next = Language_ ? static_cast<size_t>(Language_ - All.data()) + 1 : 0;
			Language_ = Next < All.size() ? &All[Next] : nullptr;
			Store_.SetLanguage(User_.Id, Language_ ? Language_->Code : "en");
			Say(T("The screens are in this language now."));
		}
		break;
	case U'i':
	{
		const bool bSilent = !Store_.IsSilent(User_.Id);
		Store_.SetSilent(User_.Id, bSilent);
		Say(bSilent ? T("No light or sound for new messages.") : T("A light and a sound for new messages."));
		break;
	}
	case U'o': Open(View::Online); break;
	case U'w': Open(View::News); break;
	case U'a':
		Selected_ = 0;
		Open(View::Announcements);
		break;
	case U's':
		Selected_ = 0;
		Open(View::Staff);
		break;
	case U'e':
		Selected_ = 0;
		LookId_ = System_.Id;
		LookBack_ = View::Main;
		Open(View::Look);
		break;
	case U'h':
		Connect(Home_);
		Say(T("Disconnected."));
		break;
	default: Closed_ = true; break;
	}
}

void Session::FindNews()
{
	News_.clear();
	using What = NewsItem::What;
	constexpr size_t kEach = 3;
	if (Device_.HasMail)
	{
		size_t Unread = 0;
		for (const Message& M : Store_.Mail(User_.Id))
		{
			if (M.Unread && ++Unread <= kEach)
			{
				News_.push_back({What::Mail, M.Author + ": " + M.Subject, M.Id});
			}
		}
		if (Unread > kEach)
		{
			News_.push_back({What::Mailbox, F("and {0} more", {std::to_string(Unread - kEach)})});
		}
	}
	const auto Own = Host_.GroupSystems && !Host_.UserGroup.Key.empty() ? Store_.SystemOfGroup(Host_.UserGroup.Key) : std::nullopt;
	if (Host_.MaxEvents > 0)
	{
		std::vector<int64_t> Systems{kMainSystem, System_.Id};
		if (Own)
		{
			Systems.push_back(Own->Id);
		}
		size_t Soon = 0;
		const int64_t Now = Host_.Now();
		for (const Event& E : Store_.Events(User_.Id, Systems))
		{
			if (E.StartsAt > Now && E.StartsAt <= Now + 86400 && ++Soon <= kEach)
			{
				News_.push_back({What::Event, F("In {0}: {1}", {HowLong(E.StartsAt - Now), E.Title}), E.Id});
			}
		}
	}
	if (Level() >= level::Moderator)
	{
		if (const int Reports = Store_.ReportCount(); Reports > 0)
		{
			News_.push_back({What::Reports, F("{0} to settle", {std::to_string(Reports)})});
		}
	}
	if (Host_.GroupSystems && Device_.HasNetwork)
	{
		const std::vector<MoveItem> Waiting = Moves(false);
		const auto Offered = std::count_if(Waiting.begin(), Waiting.end(), [](const MoveItem& M) { return M.Kind == MoveItem::What::TakeOver || M.Kind == MoveItem::What::Bring; });
		if (Offered > 0)
		{
			News_.push_back({What::Offered, Offered == 1 ? T("A board for your group") : F("{0} boards for your group", {std::to_string(Offered)})});
		}
	}
	size_t Polls = 0;
	for (const Board& B : Boards_)
	{
		for (const Message& M : CanVote() ? Store_.OpenPolls(User_.Id, B.Id) : std::vector<Message>())
		{
			if (++Polls <= kEach)
			{
				News_.push_back({What::Poll, M.Subject.starts_with("Poll: ") ? M.Subject.substr(6) : M.Subject, M.Id, B.Id});
			}
		}
	}
	for (const Board& B : Boards_)
	{
		if (B.Unread > 0)
		{
			News_.push_back({What::Board, F("{0}: {1} new", {B.Name, std::to_string(B.Unread)}), 0, B.Id});
		}
	}
	if (Own && Own->Id != System_.Id && Device_.HasNetwork)
	{
		int Unread = 0;
		for (const Board& B : Store_.Boards(User_.Id, Own->Id))
		{
			// What it only carries isn't its own.
			Unread += B.SystemId == Own->Id ? B.Unread : 0;
		}
		if (Unread > 0)
		{
			News_.push_back({What::Own, F("{0}: {1} new", {Own->Name, std::to_string(Unread)}), Own->Id});
		}
	}
}

void Session::KeyNews(char32_t K)
{
	if (MoveSelection(K, static_cast<int>(News_.size())))
	{
		return;
	}
	if (K == key::Enter)
	{
		if (!News_.empty())
		{
			// Not a reference, as opening it makes the list again.
			const NewsItem Item = News_[static_cast<size_t>(Selected_)];
			OpenNews(Item);
		}
		return;
	}
	const bool bFirst = NewsFirst_;
	Open(View::Main);
	// The keys of the menu work here too. Whoever came from the menu goes back to it.
	if (K != key::Escape && (bFirst || Lower(K) != U'q'))
	{
		KeyMain(K);
	}
}

void Session::OpenNews(const NewsItem& Item)
{
	using What = NewsItem::What;
	switch (Item.Kind)
	{
	case What::Mail: OpenById(View::Mailbox, Item.Id); break;
	case What::Mailbox:
		ItemIndex_ = 0;
		Open(View::Mailbox);
		break;
	case What::Event:
	{
		EventIndex_ = 0;
		Open(View::Calendar);
		const auto Found = std::find_if(Events_.begin(), Events_.end(), [&Item](const Event& E) { return E.Id == Item.Id; });
		if (Found == Events_.end())
		{
			Say(T("That event is off the calendar."), true);
			break;
		}
		Selected_ = EventIndex_ = static_cast<int>(Found - Events_.begin());
		Event_ = *Found;
		Coming_ = Store_.Coming(Event_.Id);
		View_ = View::OneEvent;
		break;
	}
	case What::Reports:
		Selected_ = 0;
		Open(View::Reports);
		break;
	case What::Offered:
		Selected_ = 0;
		Open(View::Manage);
		break;
	case What::Own:
		if (const auto S = Store_.GetSystem(Item.Id); S && CanEnter(*S))
		{
			Connect(*S);
		}
		else
		{
			Say(T("No answer."), true);
		}
		break;
	case What::Poll:
	case What::Board:
		if (GoToBoard(Item.BoardId) && Item.Kind == What::Poll)
		{
			OpenById(View::Messages, Item.Id);
		}
		break;
	}
}

bool Session::GoToBoard(int64_t BoardId)
{
	Open(View::Boards);
	const auto Found = std::find_if(Boards_.begin(), Boards_.end(), [BoardId](const Board& B) { return B.Id == BoardId; });
	if (Found == Boards_.end())
	{
		Say(T("That board is no longer here."), true);
		return false;
	}
	BoardIndex_ = static_cast<int>(Found - Boards_.begin());
	ItemIndex_ = 0;
	Open(View::Messages);
	return true;
}

bool Session::OpenById(View List, int64_t Id)
{
	ItemIndex_ = 0;
	Open(List);
	const auto Found = std::find_if(Items_.begin(), Items_.end(), [Id](const Message& M) { return M.Id == Id; });
	if (Found == Items_.end())
	{
		Say(T("That message has been deleted."), true);
		return false;
	}
	OpenItem(static_cast<int>(Found - Items_.begin()));
	return View_ != List;
}

int Session::After(int Index) const
{
	const auto Same = [this](int A, int B) { return Items_[static_cast<size_t>(A)].Thread != 0 && Items_[static_cast<size_t>(A)].Thread == Items_[static_cast<size_t>(B)].Thread; };
	if (Index + 1 < static_cast<int>(Items_.size()) && Same(Index, Index + 1))
	{
		return Index + 1;
	}
	// The newest conversation is at the top, so the next one is above this one, from its start.
	int At = Index;
	while (At > 0 && Same(At - 1, Index))
	{
		--At;
	}
	for (--At; At > 0 && Same(At - 1, At); --At)
	{
	}
	return At;
}

int Session::Before(int Index) const
{
	const int Count = static_cast<int>(Items_.size());
	const auto Same = [this](int A, int B) { return Items_[static_cast<size_t>(A)].Thread != 0 && Items_[static_cast<size_t>(A)].Thread == Items_[static_cast<size_t>(B)].Thread; };
	if (Index > 0 && Same(Index - 1, Index))
	{
		return Index - 1;
	}
	// The end of the one below.
	int At = Index + 1;
	while (At < Count && Same(Index, At))
	{
		++At;
	}
	while (At + 1 < Count && Same(At, At + 1))
	{
		++At;
	}
	return At < Count ? At : -1;
}

void Session::KeyAnnounce(char32_t K)
{
	switch (K)
	{
	case key::Up: --Scroll_; return;
	case key::Down: ++Scroll_; return;
	case key::PageUp: Scroll_ -= ListRows() - 3; return;
	case key::PageDown: Scroll_ += ListRows() - 3; return;
	default: break;
	}
	if (!AnnounceFirst_)
	{
		if (K == key::Enter || K == key::Escape || Lower(K) == U'q')
		{
			Open(View::Announcements);
		}
		return;
	}
	if (K != key::Enter && K != key::Escape && K != U' ')
	{
		// Not any key, as they may have been typing when it came up.
		Say(T("Press Enter when you have read it."));
		return;
	}
	Store_.SetSeenAnnouncement(User_.Id, Announcement_.Id);
	if (!ShowUnseen())
	{
		AnnounceFirst_ = false;
		Open(View::Main);
		ShowNewsFirst();
	}
}

void Session::DrawAnnounce()
{
	Screen_.Put(1, 1, AnnounceFirst_ ? Banner_ : T("Announcements"), AnnounceFirst_ ? Attr(color::LightGreen) : kLabel);
	Screen_.Put(1, 2, F("To all players, {0}", {When(Announcement_.PostedAt)}), kNew);
	DrawMessage(Decode(Announcement_.Text));
	Help_ = AnnounceFirst_ ? T("Enter:Go on") : T("Q:Back");
}

void Session::KeyAnnouncements(char32_t K)
{
	if (MoveSelection(K, static_cast<int>(Announcements_.size())))
	{
		return;
	}
	const bool bStaff = Level() >= level::Moderator;
	switch (Lower(K))
	{
	case key::Escape:
	case U'q': Open(View::Main); break;
	case key::Enter:
		if (!Announcements_.empty())
		{
			Announcement_ = Announcements_[static_cast<size_t>(Selected_)];
			Scroll_ = 0;
			View_ = View::Announce;
		}
		break;
	case U'a':
		if (!bStaff)
		{
			break;
		}
		if (const std::string Refusal = MutedRefusal(); !Refusal.empty())
		{
			Say(Refusal, true);
			break;
		}
		StartWriting();
		WritingAnnouncement_ = true;
		WritingIdle_ = WritingMail_ = false;
		WriteBack_ = View::Announcements;
		SubjectText_.clear();
		View_ = View::Body;
		break;
	case U'd':
		if (!bStaff || Announcements_.empty())
		{
			break;
		}
		if (!DeleteArmed_)
		{
			DeleteArmed_ = true;
			Say(T("Press D again to take it back."));
			break;
		}
		{
			const bool bDeleted = Store_.DeleteAnnouncement(Announcements_[static_cast<size_t>(Selected_)].Id);
			if (bDeleted)
			{
				Log("took back an announcement");
			}
			Open(View::Announcements);
			Say(bDeleted ? T("Taken back.") : T("Unable to take it back."), !bDeleted);
		}
		break;
	default: break;
	}
}

void Session::DrawAnnouncements()
{
	const bool bStaff = Level() >= level::Moderator;
	const bool bWide = Screen_.Columns() >= 60;
	const int Count = static_cast<int>(Announcements_.size());
	Screen_.Put(1, 1, T("Announcements"), kLabel);
	if (Count == 0)
	{
		Screen_.Put(2, FirstRow() + 1, T("There are none now."), kNormal);
	}
	const int Top = ListTop(Selected_, Count);
	for (int i = Top; i < Count && i < Top + ListRows(); ++i)
	{
		const Announcement& A = Announcements_[static_cast<size_t>(i)];
		const int Y = FirstRow() + i - Top;
		const bool bSelected = i == Selected_;
		if (bSelected)
		{
			Screen_.Fill(Y, kSelected);
		}
		const std::u32string Text = ReadCodes(Decode(A.Text), false).Text;
		Screen_.Put(1, Y, When(A.PostedAt), bSelected ? kSelected : kDim, bWide ? 16 : 10);
		// Who wrote it is only for the staff.
		const int X = bStaff && bWide ? 36 : bWide ? 19 : 12;
		if (X == 36)
		{
			Screen_.Put(19, Y, A.By.Name, bSelected ? kSelected : kLabel, 16);
		}
		Screen_.Put(X, Y, Text.substr(0, Text.find(U'\n')), bSelected ? kSelected : kBright);
	}
	Help_ = F("{0}{1}Q:Back", {std::string(Count > 0 ? T("Enter:Read  ") : ""), (bStaff ? Count > 0 ? T("A:Write one  D:Take back  ") : T("A:Write one  ") : "")});
}

void Session::StartFind()
{
	FindBack_ = View_;
	NameText_.clear();
	View_ = View::Find;
}

void Session::FindEntered(const std::string& Text)
{
	if (Decode(Text).size() < 2)
	{
		Say(T("Type two letters or more."), true);
		return;
	}
	std::vector<int64_t> Ids;
	if (FindBack_ != View::Mailbox)
	{
		// Those they can read now, not when the list was made.
		Open(View::Boards);
		for (const Board& B : Boards_)
		{
			Ids.push_back(B.Id);
		}
		if (Ids.empty())
		{
			Say(T("There are no boards here."), true);
			return;
		}
		// The list they came from may be of a board that is gone.
		BoardIndex_ = std::clamp(BoardIndex_, 0, static_cast<int>(Boards_.size()) - 1);
	}
	Found_ = Store_.Search(User_.Id, Ids, Text);
	FindText_ = Text;
	FoundIndex_ = 0;
	Open(View::Found);
}

void Session::KeyFound(char32_t K)
{
	const bool bMoved = MoveSelection(K, static_cast<int>(Found_.size()));
	FoundIndex_ = Selected_;
	if (bMoved)
	{
		return;
	}
	switch (Lower(K))
	{
	case key::Enter:
		if (!Found_.empty())
		{
			Message& Item = Found_[static_cast<size_t>(Selected_)];
			if (FindBack_ == View::Mailbox ? OpenById(View::Mailbox, Item.Id) : GoToBoard(Item.BoardId) && OpenById(View::Messages, Item.Id))
			{
				Item.Unread = false;
				FromFound_ = true;
			}
		}
		break;
	case U'f':
	{
		const View Back = FindBack_;
		StartFind();
		FindBack_ = Back;
		break;
	}
	case key::Escape:
	case U'q': Open(FindBack_); break;
	default: break;
	}
}

void Session::DrawFound()
{
	const bool bMail = FindBack_ == View::Mailbox;
	const int W = Screen_.Columns();
	const int Count = static_cast<int>(Found_.size());
	Screen_.Put(1, 1, F("{0} with: {1}", {(static_cast<size_t>(Count) >= kMaxFound ? F("The newest {0}", {std::to_string(Count)}) : std::to_string(Count)), FindText_}), kLabel);
	if (Count == 0)
	{
		Screen_.Put(2, FirstRow() + 1, T("Nothing was found."), kNormal);
	}
	const int Top = ListTop(Selected_, Count);
	const int AuthorWidth = W >= 60 ? 20 : 11;
	const int PlaceX = W >= 60 ? W - 17 : W;
	for (int i = Top; i < Count && i < Top + ListRows(); ++i)
	{
		const Message& Item = Found_[static_cast<size_t>(i)];
		const int Y = FirstRow() + i - Top;
		const bool bSelected = i == Selected_;
		if (bSelected)
		{
			Screen_.Fill(Y, kSelected);
		}
		Screen_.Put(1, Y, Item.Unread ? "*" : " ", bSelected ? kSelected : kNew);
		Screen_.Put(3, Y, Item.Author, bSelected ? kSelected : kLabel, AuthorWidth);
		Screen_.Put(4 + AuthorWidth, Y, Item.Subject, bSelected ? kSelected : Item.Unread ? kBright : kNormal, PlaceX - AuthorWidth - 5);
		const auto B = std::find_if(Boards_.begin(), Boards_.end(), [&Item](const Board& Each) { return Each.Id == Item.BoardId; });
		if (PlaceX < W)
		{
			Screen_.Put(PlaceX, Y, bMail || B == Boards_.end() ? When(Item.PostedAt) : B->Name, bSelected ? kSelected : kDim, 16);
		}
	}
	Help_ = F("{0}F:Find something else  Q:Back", {std::string(Count > 0 ? T("Enter:Read  ") : "")});
}

void Session::DrawNews()
{
	// As in NewsItem::What.
	static constexpr const char* Names[] = {"Mail", "", "Event", "Poll", "Board", "Yours", "Reports", "Offer"};
	const int Count = static_cast<int>(News_.size());
	Screen_.Put(1, 1, NewsFirst_ ? Banner_ : T("What's new"), NewsFirst_ ? Attr(color::LightGreen) : kLabel);
	if (Count == 0)
	{
		Screen_.Put(2, FirstRow() + 1, T("Nothing is new."), kNormal);
	}
	const int Top = ListTop(Selected_, Count);
	for (int i = Top; i < Count && i < Top + ListRows(); ++i)
	{
		const NewsItem& Item = News_[static_cast<size_t>(i)];
		const int Y = FirstRow() + i - Top;
		const bool bSelected = i == Selected_;
		if (bSelected)
		{
			Screen_.Fill(Y, kSelected);
		}
		Screen_.Put(1, Y, T(Names[static_cast<size_t>(Item.Kind)]), bSelected ? kSelected : kLabel);
		Screen_.Put(10, Y, Item.Text, bSelected ? kSelected : kBright);
	}
	Help_ = std::string(Count > 0 ? T("Enter:Open  ") : "") + (NewsFirst_ ? T("Esc:Main menu  Q:Log off") : T("Q:Back"));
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
	else if (K == U'!')
	{
		const auto S = Store_.GetSystem(Systems_[static_cast<size_t>(Selected_)].Id);
		if (!S || S->Id == kMainSystem)
		{
			Say(S ? T("That is the server's own.") : T("It is gone."), true);
			return;
		}
		Report Item;
		Item.Kind = Report::What::Look;
		Item.TargetId = S->Id;
		Item.AuthorId = S->IdleBy;
		const auto Found = S->IdleBy != 0 ? Store_.FindUsers("#" + std::to_string(S->IdleBy)) : std::vector<User>();
		Item.Author = Found.empty() ? std::string() : Found.front().Name;
		Item.Place = "@" + std::to_string(S->Id);
		Item.Subject = S->Name;
		Item.Body = S->Idle;
		ReportItem(Item);
	}
	else if (K == key::Enter)
	{
		// As it is now, not when the list was made.
		const int64_t Id = Systems_[static_cast<size_t>(Selected_)].Id;
		const auto S = Id == kMainSystem ? std::optional<System>(MainSystem()) : Store_.GetSystem(Id);
		if (!S || !CanEnter(*S))
		{
			Say(S ? T("That board is for members only.") : T("No answer."), true);
			return;
		}
		Connect(*S);
	}
}

void Session::KeyManage(char32_t K)
{
	if (MoveSelection(K, Own_ ? kManageRows + static_cast<int>(OwnBoards_.size()) : 1 + static_cast<int>(Moves_.size())))
	{
		return;
	}
	if (K == key::Escape || Lower(K) == U'q')
	{
		Open(View::Main);
		return;
	}
	if (!Own_ && Selected_ > 0)
	{
		const MoveItem Item = Moves_[static_cast<size_t>(Selected_ - 1)];
		if (K == key::Enter)
		{
			DoMove(Item);
		}
		else if (Lower(K) == U'd')
		{
			Decline(Item);
		}
		return;
	}
	if (!Own_)
	{
		if (K == key::Enter && Host_.UserGroup.Leader)
		{
			NameText_ = Decode(Host_.UserGroup.Name).substr(0, 24);
			View_ = View::SystemName;
		}
		return;
	}
	if (Lower(K) == U'l' && Host_.HasGroupLog)
	{
		if (Need(right::Boards))
		{
			const bool bOn = !Store_.LogReports(Own_->Id);
			Store_.SetLogReports(Own_->Id, bOn);
			Say(bOn ? T("Each day there is a post about what happened.") : T("No more posts about each day."));
		}
		return;
	}
	if (Selected_ < kManageRows)
	{
		static const int Rights[kManageRows] = {right::Settings, right::Settings, right::Boards, right::Boards, right::Members, right::Settings, right::Boards};
		if (K == key::Enter && Selected_ == 6 && !Host_.UserGroup.Leader)
		{
			Say(T("Only the leader can do that."), true);
			return;
		}
		if (K != key::Enter || !Need(Rights[Selected_]))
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
			// The one for the log doesn't count.
			if (std::count_if(OwnBoards_.begin(), OwnBoards_.end(), [](const Board& B) { return !B.MembersOnly; }) >= Host_.MaxGroupBoards)
			{
				Say(T("You have as many boards as you can."), true);
				return;
			}
			NameText_.clear();
			View_ = View::BoardName;
		}
		else
		{
			if (Selected_ == 5)
			{
				Selected_ = 0;
				LookId_ = Own_->Id;
				LookBack_ = View::Manage;
				Open(View::Look);
				return;
			}
			const View Next = Selected_ == 3 ? View::Carry : Selected_ == 6 ? View::Move : View::Members;
			Selected_ = 0;
			Open(Next);
		}
		return;
	}
	const bool bChange = Lower(K) == U's' || Lower(K) == U'r' || Lower(K) == U'd';
	if (!bChange || !Need(right::Boards))
	{
		return;
	}
	const Board B = OwnBoards_[static_cast<size_t>(Selected_ - kManageRows)];
	switch (Lower(K))
	{
	case U's':
		if (B.MembersOnly)
		{
			Say(T("That one is only for members."), true);
			return;
		}
		Store_.UpdateBoard(B.Id, !B.Shared, B.ReadOnly);
		Open(View::Manage);
		Say(B.Shared ? T("Other boards can no longer carry it.") : T("Any board on the network can carry it now."));
		break;
	case U'r':
		Store_.UpdateBoard(B.Id, B.Shared, !B.ReadOnly);
		Open(View::Manage);
		break;
	case U'd':
		if (!DeleteArmed_)
		{
			DeleteArmed_ = true;
			Say(T("Press D again to delete it and its messages for good."));
			return;
		}
		Store_.DeleteBoard(B.Id);
		Open(View::Manage);
		Say(T("Deleted."));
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
	else if (K == key::Enter && !NetworkBoards_.empty() && Need(right::Boards))
	{
		const Board& B = NetworkBoards_[static_cast<size_t>(Selected_)];
		Store_.SetCarried(Own_->Id, B.Id, !B.Carried);
		Open(View::Carry);
	}
}

void Session::KeyMembers(char32_t K)
{
	if (MoveSelection(K, static_cast<int>(Members_.size())))
	{
		return;
	}
	if (K == key::Escape || Lower(K) == U'q' || !Own_)
	{
		Selected_ = 4;
		Open(View::Manage);
	}
	else if (K == key::Enter && !Members_.empty())
	{
		Member_ = Members_[static_cast<size_t>(Selected_)];
		Open(View::MemberRights);
	}
}

bool Session::GetLook()
{
	const auto Now = Store_.GetSystem(LookId_);
	if (!Now || !(IsStaff() || Has(LookId_, right::Settings)))
	{
		return false;
	}
	Look_ = *Now;
	if (Look_.Id == kMainSystem)
	{
		Look_.Name = Host_.SystemName;
	}
	return true;
}

void Session::KeyLook(char32_t K)
{
	if (MoveSelection(K, 3))
	{
		return;
	}
	if (K == key::Escape || Lower(K) == U'q')
	{
		Selected_ = LookBack_ == View::Manage ? 5 : 0;
		Open(LookBack_);
		return;
	}
	if (K != key::Enter)
	{
		return;
	}
	if (!GetLook())
	{
		Say(T("You don't have the right to do that. Ask your leader."), true);
		return;
	}
	if (Selected_ == 2)
	{
		StartWriting();
		WritingIdle_ = true;
		WritingMail_ = WritingAnnouncement_ = false;
		WriteBack_ = View::Look;
		SubjectText_.clear();
		BodyText_ = Decode(Look_.Idle);
		View_ = View::Body;
		return;
	}
	// The trim has one choice more: none.
	const int First = Selected_ == 0 ? (Look_.Color + 1) % kGlowCount : Look_.Color;
	const int Second = Selected_ == 1 ? (Look_.Color2 + 2) % (kGlowCount + 1) - 1 : Look_.Color2;
	Store_.SetColors(LookId_, First, Second);
	Open(View::Look);
}

void Session::KeyMemberRights(char32_t K)
{
	if (MoveSelection(K, kRightCount))
	{
		return;
	}
	if (K == key::Escape || Lower(K) == U'q' || !Own_)
	{
		Selected_ = 0;
		Open(View::Members);
		for (size_t i = 0; i < Members_.size(); ++i)
		{
			if (Members_[i].Who.Id == Member_.Who.Id)
			{
				Selected_ = static_cast<int>(i);
			}
		}
	}
	else if (K == key::Enter)
	{
		const int Right = kRights[Selected_].Bit;
		if (const std::string Refusal = RightsRefusal(Right); !Refusal.empty())
		{
			Say(Refusal, true);
			return;
		}
		// Someone else may have changed the others meanwhile.
		Member_.Rights = Store_.Rights(Own_->Id, Member_.Who.Id) ^ Right;
		Store_.SetRights(Own_->Id, Member_.Who.Id, Member_.Rights);
		Say((Member_.Rights & Right) != 0 ? T("Given. It works at once.") : T("Taken away."));
	}
}

void Session::NameEntered(const std::string& Name)
{
	if (const std::string Refusal = MutedRefusal(); !Refusal.empty())
	{
		Say(Refusal, true);
		return;
	}
	if (View_ == View::ServerBoard)
	{
		const bool bOk = RenameId_ != 0 ? Store_.RenameBoard(RenameId_, Name) : Store_.AddBoard(kMainSystem, Name) != 0;
		if (bOk)
		{
			Log((RenameId_ != 0 ? "renamed a board to " : "added the board ") + Name);
		}
		Open(View::ServerBoards);
		Say(!bOk ? T("Unable to do that.") : RenameId_ != 0 ? T("Renamed.") : T("Added."), !bOk);
		return;
	}
	if (Own_ && !Need(View_ == View::BoardName ? right::Boards : right::Settings))
	{
		return;
	}
	if (!Own_ && !Host_.UserGroup.Leader)
	{
		Say(T("Only the leader can start a board."), true);
		return;
	}
	if (View_ == View::BoardName)
	{
		const bool bAdded = Own_ && Store_.AddBoard(Own_->Id, Name) != 0;
		Open(View::Manage);
		Say(bAdded ? T("Added.") : T("Unable to add it."), !bAdded);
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
			Store_.AddBoard(Id, T("General"));
		}
		Own_ = OwnSystem();
	}
	if (!Own_ || (!bNew && !Store_.UpdateSystem(Own_->Id, Name, Own_->Access)))
	{
		Say(T("Another board has that name."), true);
		return;
	}
	Open(View::Manage);
	Say(bNew ? T("Your board is on the network, for members only.") : T("Renamed."));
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
	else if (Lower(K) == U'f' && !Boards_.empty())
	{
		StartFind();
	}
	else if (K == key::Enter && !Boards_.empty())
	{
		BoardIndex_ = Selected_;
		ItemIndex_ = 0;
		Open(View::Messages);
	}
	else if (Lower(K) == U'a')
	{
		if (System_.Id == kMainSystem && Level() >= level::Sysop)
		{
			Selected_ = 0;
			Open(View::ServerBoards);
			KeyServerBoards(key::Enter);
			return;
		}
		if (!Has(System_.Id, right::Boards))
		{
			Say(System_.Id == kMainSystem ? T("The server's owner sets up these boards.") : T("You can't add boards here."), true);
			return;
		}
		// The same as from the screen for running it.
		Open(View::Manage);
		Selected_ = 2;
		KeyManage(key::Enter);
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
		// From the start of the oldest conversation, which is the last in the list.
		int First = static_cast<int>(Items_.size()) - 1;
		while (First > 0 && Items_[static_cast<size_t>(First)].Thread != 0 && Items_[static_cast<size_t>(First - 1)].Thread == Items_[static_cast<size_t>(First)].Thread)
		{
			--First;
		}
		for (int i = First; i >= 0; i = After(i))
		{
			if (Items_[static_cast<size_t>(i)].Unread)
			{
				OpenItem(i);
				return;
			}
		}
		Say(T("Nothing new."));
	}
	else if (Lower(K) == (bMail ? U'w' : U'p'))
	{
		To_ = User{};
		SubjectText_.clear();
		ReplyTo_ = 0;
		Compose(bMail, View_);
	}
	else if (!bMail && Lower(K) == U'v')
	{
		StartPoll();
	}
	else if (Lower(K) == U'f')
	{
		StartFind();
	}
}

void Session::OpenItem(int Index)
{
	const bool bMail = View_ == View::Mailbox || View_ == View::ReadMail;
	if (!bMail && !FreshBoard())
	{
		Open(View::Boards);
		Say(T("That board is no longer here."), true);
		return;
	}
	const int64_t Id = Items_[static_cast<size_t>(Index)].Id;
	auto Found = bMail ? Store_.ReadMail(User_.Id, Id) : Store_.Read(User_.Id, Id);
	if (!Found)
	{
		Say(T("That message has been deleted."), true);
		return;
	}
	Current_ = std::move(*Found);
	Poll_ = bMail ? std::nullopt : Store_.GetPoll(User_.Id, Id);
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
	if (Poll_ && K > U'0' && K <= U'0' + Poll_->Choices.size())
	{
		Vote(static_cast<int>(K - U'1'));
		return;
	}
	switch (Lower(K))
	{
	case key::Up: --Scroll_; return;
	case key::Down: ++Scroll_; return;
	case key::PageUp: Scroll_ -= ListRows() - 3; return;
	case key::PageDown: Scroll_ += ListRows() - 3; return;
	case key::Escape:
	case U'q': Open(FromFound_ ? View::Found : ListView); return;
	case key::Right:
	case U'n':
		if (const int Next = After(ItemIndex_); Next >= 0) { OpenItem(Next); } else { Say(T("That was the top of the list.")); }
		return;
	case key::Left:
	case U'p':
		if (const int Last = Before(ItemIndex_); Last >= 0) { OpenItem(Last); } else { Say(T("That was the end of the list.")); }
		return;
	case key::Copy:
		// Without the colors, as it is most likely for another program.
		Copied_ = Encode(ReadCodes(Decode(Current_.Body), false).Text);
		Say(T("Copied the whole message."));
		return;
	case U'r':
	case U'm':
		if (Lower(K) == U'm' && (bMail || !Device_.HasMail))
		{
			return;
		}
		if (Lower(K) == U'm' && Store_.FindUsers("#" + std::to_string(Current_.AuthorId)).empty())
		{
			// The log writes, but doesn't read.
			Say(T("There is nobody to write to."), true);
			return;
		}
		{
			const std::string Subject = Current_.Subject.starts_with("Re: ") ? Current_.Subject : "Re: " + Current_.Subject;
			SubjectText_ = Decode(Subject).substr(0, static_cast<size_t>(Host_.MaxSubject));
			To_ = User{Current_.AuthorId, Current_.Author};
			ReplyTo_ = Current_.Id;
			Compose(bMail || Lower(K) == U'm', View_);
		}
		return;
	case U'b':
		if (bMine)
		{
			Say(T("You can't block yourself."), true);
			return;
		}
		{
			const bool bBlock = !Store_.IsBlocked(User_.Id, Current_.AuthorId);
			Store_.SetBlocked(User_.Id, Current_.AuthorId, bBlock);
			Say(bBlock ? F("{0} is blocked. Press B again to undo.", {Current_.Author}) : F("{0} is no longer blocked.", {Current_.Author}));
		}
		return;
	case U'k':
		if (!bMail && !CanDelete(Boards_[static_cast<size_t>(BoardIndex_)]))
		{
			Say(T("Only moderators can pin messages."), true);
			return;
		}
		{
			const bool bKeep = !Current_.Kept;
			if (!(bMail ? Store_.SetSaved(User_.Id, Current_.Id, bKeep) : Store_.SetPinned(Current_.Id, bKeep)))
			{
				Say(T("Unable to change it."), true);
				return;
			}
			Current_.Kept = bKeep;
			Say(bMail ? (bKeep ? T("Saved. It won't be dropped for age.") : T("No longer saved.")) : bKeep ? T("Pinned to the top of the board.") : T("No longer pinned."));
		}
		return;
	case U'!':
		if (bMine)
		{
			Say(T("You wrote this yourself."), true);
			return;
		}
		{
			Report Item;
			Item.Kind = bMail ? Report::What::Mail : Report::What::Post;
			Item.TargetId = Current_.Id;
			Item.AuthorId = Current_.AuthorId;
			Item.Author = Current_.Author;
			Item.Place = bMail ? "private mail" : Boards_[static_cast<size_t>(BoardIndex_)].Name;
			Item.Subject = Current_.Subject;
			Item.Body = Current_.Body;
			ReportItem(Item);
		}
		return;
	case U'd':
		if (!bMail && !bMine && !CanDelete(Boards_[static_cast<size_t>(BoardIndex_)]))
		{
			Say(T("You can only delete your own messages."), true);
		}
		else if (const std::string Refusal = bMail || bMine || Has(Boards_[static_cast<size_t>(BoardIndex_)].SystemId, right::Moderate) ? std::string() : StaffRefusal(Current_.AuthorId); !Refusal.empty())
		{
			Say(Refusal, true);
		}
		else if (!DeleteArmed_)
		{
			DeleteArmed_ = true;
			Say(T("Press D again to delete this for good."));
			// Key() clears this after the next key.
		}
		else
		{
			const bool bDeleted = bMail ? Store_.DeleteMail(User_.Id, Current_.Id) : Store_.DeleteMessage(Current_.Id);
			if (bDeleted && !bMail && !bMine && !Has(Boards_[static_cast<size_t>(BoardIndex_)].SystemId, right::Moderate))
			{
				Log("deleted a post by " + NameOf(Current_.AuthorId, Current_.Author) + ": " + Current_.Subject);
			}
			Open(ListView);
			Say(bDeleted ? T("Deleted.") : T("Unable to delete it."), !bDeleted);
		}
		return;
	default: return;
	}
}

std::string Session::PostRefusal()
{
	if (const std::string Refusal = T(Host_.WriteRefusal()); !Refusal.empty())
	{
		return Refusal;
	}
	if (const auto B = FreshBoard(); !B || !CanPost(*B))
	{
		return T("You can no longer post here.");
	}
	if (!IsStaff() && Host_.MaxGroupPostsPerHour > 0)
	{
		const auto Hosts = Store_.GetSystem(Boards_[static_cast<size_t>(BoardIndex_)].SystemId);
		if (!(Hosts && IsMember(*Hosts)) && Store_.RecentPosts(User_.Id, Host_.UserGroup.Key) >= Host_.MaxGroupPostsPerHour)
		{
			return Host_.UserGroup.Key.empty() ? T("You have posted a lot. Try again later.") : F("The {0} have posted a lot. Try again later.", {Host_.UserGroup.Name});
		}
	}
	return std::string();
}

void Session::StartPoll()
{
	if (const auto B = FreshBoard(); !B || !CanPost(*B))
	{
		Say(!B ? T("That board is no longer here.") : B->ReadOnly ? T("Only moderators can post here.") : T("Visitors can only read here."), true);
		return;
	}
	if (const std::string Refusal = MutedRefusal(); !Refusal.empty())
	{
		Say(Refusal, true);
		return;
	}
	NameText_.clear();
	NewChoices_.clear();
	View_ = View::PollQuestion;
}

void Session::PollEntered(const std::string& Text)
{
	const std::string Clean = Trim(Host_.Filter(Text));
	if (View_ == View::PollQuestion)
	{
		if (Clean.empty())
		{
			Say(T("Type a question."), true);
			return;
		}
		SubjectText_ = Decode("Poll: " + Clean).substr(0, static_cast<size_t>(Host_.MaxSubject));
		NameText_.clear();
		View_ = View::PollChoice;
		return;
	}
	if (!Clean.empty() && NewChoices_.size() < kMaxChoices)
	{
		if (std::find(NewChoices_.begin(), NewChoices_.end(), Clean) != NewChoices_.end())
		{
			Say(T("You have that one already."), true);
			return;
		}
		NewChoices_.push_back(Clean);
		NameText_.clear();
		return;
	}
	if (NewChoices_.size() < 2)
	{
		Say(T("A poll needs two choices or more."), true);
		return;
	}
	// They can wait here, and press Enter again.
	std::string Refusal = MutedRefusal();
	Refusal = Refusal.empty() ? PostRefusal() : Refusal;
	if (!Refusal.empty())
	{
		Say(Refusal, true);
		return;
	}
	// For reports and copying, which only know text.
	std::string Body;
	for (size_t i = 0; i < NewChoices_.size(); ++i)
	{
		Body += (i > 0 ? "\n" : "") + std::to_string(i + 1) + ". " + NewChoices_[i];
	}
	const int64_t BoardId = Boards_[static_cast<size_t>(BoardIndex_)].Id;
	if (!Store_.Post(User_.Id, BoardId, Encode(SubjectText_), Body, Host_.UserGroup.Key, NewChoices_))
	{
		Say(T("Unable to post that."), true);
		return;
	}
	ItemIndex_ = 0;
	Open(View::Messages);
	Say(T("Posted. Open it to vote."));
	Host_.Written(0, BoardId);
}

void Session::Vote(int Choice)
{
	if (!CanVote())
	{
		Say(T("Visitors can't vote here."), true);
		return;
	}
	const bool bVoted = !Poll_->Ended && Store_.Vote(User_.Id, Current_.Id, Choice);
	if (const auto Now = Store_.GetPoll(User_.Id, Current_.Id))
	{
		Poll_ = Now;
	}
	Say(bVoted ? T("Voted. You can change it until it ends.") : T("This poll has ended."), !bVoted);
}

void Session::DrawPoll()
{
	const int W = Screen_.Columns();
	const int Total = Poll_->Total();
	const bool bShow = Poll_->Mine >= 0 || Poll_->Ended || Current_.AuthorId == User_.Id;
	const int RightX = W - 11;
	int Y = 4;
	for (size_t i = 0; i < Poll_->Choices.size() && Y < Screen_.Rows() - 4; ++i, ++Y)
	{
		const Poll::Choice& C = Poll_->Choices[i];
		const bool bMine = static_cast<int>(i) == Poll_->Mine;
		Screen_.Put(1, Y, bMine ? ">" : " ", kNew);
		Screen_.Put(2, Y, std::to_string(i + 1), kLabel);
		Screen_.Put(4, Y, C.Text, bMine ? kBright : kNormal, RightX - 5);
		if (!bShow)
		{
			continue;
		}
		const int Percent = Total > 0 ? (C.Votes * 100 + Total / 2) / Total : 0;
		const std::string Number = std::to_string(C.Votes);
		const std::string Share = std::to_string(Percent) + "%";
		Screen_.Put(RightX + 5 - static_cast<int>(Number.size()), Y, Number, kBright);
		Screen_.Put(RightX + 10 - static_cast<int>(Share.size()), Y, Share, kDim);
		const int Start = 4 + kMaxChoice + 2;
		if (RightX - Start >= 10)
		{
			Screen_.Put(Start, Y, std::u32string(static_cast<size_t>(Percent * (RightX - Start - 1) / 100), U'\u2588'), Attr(bMine ? color::LightCyan : color::Cyan));
		}
	}
	++Y;
	Screen_.Put(2, Y, Total == 1 ? T("1 player has voted.") : F("{0} players have voted.", {std::to_string(Total)}), kNormal);
	Screen_.Put(2, Y + 1, Poll_->Ended ? F("It ended {0}.", {When(Poll_->EndsAt)}) : F("It ends {0}.", {When(Poll_->EndsAt)}), kDim);
	if (Status_.empty() && !bShow)
	{
		Say(T("Press a number to vote, and see the results."));
	}
}

void Session::KeyOnline(char32_t K)
{
	if (K == key::Escape || K == key::Enter || Lower(K) == U'q')
	{
		Open(View::Main);
	}
}

int64_t Session::CalendarToAdd()
{
	if (System_.Id == kMainSystem && IsStaff())
	{
		return kMainSystem;
	}
	// Their own group's, also while they are on the server's. Not while they visit another's.
	const auto Own = OwnSystem();
	return Own && Has(Own->Id, right::Announce) && (System_.Id == kMainSystem || System_.Id == Own->Id) ? Own->Id : 0;
}

bool Session::CanRemove(const Event& E)
{
	return E.By.Id == User_.Id || Has(E.SystemId, right::Moderate) || (IsStaff() && StaffRefusal(E.By.Id).empty());
}

void Session::KeyCalendar(char32_t K)
{
	const bool bMoved = MoveSelection(K, static_cast<int>(Events_.size()));
	EventIndex_ = Selected_;
	if (bMoved)
	{
		return;
	}
	switch (Lower(K))
	{
	case key::Enter:
		if (!Events_.empty())
		{
			Event_ = Events_[static_cast<size_t>(Selected_)];
			Coming_ = Store_.Coming(Event_.Id);
			View_ = View::OneEvent;
		}
		break;
	case U'a':
		if (const int64_t Id = CalendarToAdd(); Id == 0)
		{
			Say(System_.Id == kMainSystem ? T("Only moderators can add events here.") : T("You don't have the right to add events here."), true);
		}
		else if (const std::string Refusal = MutedRefusal(); !Refusal.empty())
		{
			Say(Refusal, true);
		}
		else
		{
			Event_ = Event{};
			Event_.SystemId = Id;
			const auto S = Store_.GetSystem(Id);
			Event_.SystemName = Id == kMainSystem || !S ? Host_.SystemName : S->Name;
			NameText_.clear();
			View_ = View::EventTitle;
		}
		break;
	case U'z':
		NameText_.clear();
		View_ = View::Zone;
		break;
	case key::Escape:
	case U'q': Open(View::Main); break;
	default: break;
	}
}

void Session::EventEntered(const std::string& Text)
{
	const std::string Clean = Trim(Host_.Filter(Text));
	if (View_ == View::EventTitle)
	{
		if (Clean.empty())
		{
			Say(T("Type what it is, such as Boss fight."), true);
			return;
		}
		Event_.Title = Clean;
		NameText_.clear();
		View_ = View::EventWhen;
		return;
	}
	const int64_t Now = Host_.Now();
	if (View_ == View::EventWhen)
	{
		// They type it as their own clock has it.
		const auto Typed = ReadTime(Text, Now + Zone_ * 60);
		const auto When = Typed ? std::optional<int64_t>(*Typed - Zone_ * 60) : Typed;
		if (!When || *When <= Now || *When > Now + 366 * 86400)
		{
			Say(!When ? T("That isn't a time. Type it like the ones below.") : *When <= Now ? T("That has passed already.") : T("That is more than a year away."), true);
			return;
		}
		Event_.StartsAt = *When;
		NameText_.clear();
		View_ = View::EventPlace;
		return;
	}
	// They can wait here, and press Enter again.
	std::string Refusal = MutedRefusal();
	Refusal = Refusal.empty() ? T(Host_.WriteRefusal()) : Refusal;
	Refusal = Refusal.empty() && CalendarToAdd() != Event_.SystemId ? T("You can no longer add events there.") : Refusal;
	if (!Refusal.empty())
	{
		Say(Refusal, true);
		return;
	}
	const bool bAdded = Store_.AddEvent(User_.Id, Event_.SystemId, Event_.Title, Clean, Event_.StartsAt);
	EventIndex_ = 0;
	Open(View::Calendar);
	Say(bAdded ? T("It is on the calendar.") : T("That calendar is full. Take an event off it first."), !bAdded);
	if (bAdded)
	{
		Host_.Written(0, 0);
	}
}

void Session::KeyOneEvent(char32_t K)
{
	switch (Lower(K))
	{
	case key::Escape:
	case U'q': Open(View::Calendar); return;
	case U'c':
		if (!Store_.SetComing(User_.Id, Event_.Id, !Event_.Mine))
		{
			Say(T("That event is off the calendar."), true);
			return;
		}
		Event_.Mine = !Event_.Mine;
		Coming_ = Store_.Coming(Event_.Id);
		Say(Event_.Mine ? T("You are coming. You will be reminded.") : T("You are not coming."));
		return;
	case U'!':
		if (Event_.By.Id == User_.Id)
		{
			Say(T("This is your own."), true);
			return;
		}
		{
			Report Item;
			Item.Kind = Report::What::Event;
			Item.TargetId = Event_.Id;
			Item.AuthorId = Event_.By.Id;
			Item.Author = Event_.By.Name;
			Item.Place = "the calendar of " + Event_.SystemName;
			Item.Subject = Event_.Title;
			Item.Body = Event_.Place;
			ReportItem(Item);
		}
		return;
	case U'd':
		if (!CanRemove(Event_))
		{
			Say(T("You can only take off your own."), true);
		}
		else if (!DeleteArmed_)
		{
			DeleteArmed_ = true;
			Say(T("Press D again to take it off."));
		}
		else
		{
			const bool bDeleted = Store_.DeleteEvent(Event_.Id);
			if (bDeleted && Event_.By.Id != User_.Id && !Has(Event_.SystemId, right::Moderate))
			{
				Log("deleted an event by " + NameOf(Event_.By.Id, Event_.By.Name) + ": " + Event_.Title);
			}
			Open(View::Calendar);
			Say(bDeleted ? T("Taken off the calendar.") : T("Unable to take it off."), !bDeleted);
		}
		return;
	default: return;
	}
}

void Session::DrawCalendar()
{
	const int W = Screen_.Columns();
	const bool bWide = W >= 60;
	const int Count = static_cast<int>(Events_.size());
	const int64_t Now = Host_.Now();
	Screen_.Put(1, 1, T("Calendar"), kLabel);
	if (Count == 0)
	{
		Screen_.Put(2, FirstRow() + 1, T("Nothing is planned."), kNormal);
	}
	const int Top = ListTop(Selected_, Count);
	const int TitleX = bWide ? 33 : 14;
	const int HostX = bWide ? W - 17 : W;
	for (int i = Top; i < Count && i < Top + ListRows(); ++i)
	{
		const Event& E = Events_[static_cast<size_t>(i)];
		const int Y = FirstRow() + i - Top;
		const bool bSelected = i == Selected_;
		const auto Color = [bSelected](uint8_t InAttr) { return bSelected ? kSelected : InAttr; };
		if (bSelected)
		{
			Screen_.Fill(Y, kSelected);
		}
		Screen_.Put(1, Y, E.Mine ? "*" : " ", Color(kNew));
		const bool bOn = E.StartsAt <= Now;
		Screen_.Put(2, Y, bOn ? T("now") : F("in {0}", {HowLong(E.StartsAt - Now)}), Color(bOn || E.StartsAt - Now <= kEventSoon ? kNew : kLabel), 12);
		if (bWide)
		{
			Screen_.Put(15, Y, When(E.StartsAt), Color(kDim), 17);
			Screen_.Put(HostX, Y, E.SystemId == kMainSystem ? Host_.SystemName : E.SystemName, Color(kLabel), 16);
		}
		Screen_.Put(TitleX, Y, E.Title, Color(kBright), HostX - TitleX - 1);
	}
	Help_ = bWide ? F("{0}{1}Z:Time zone  Q:Back", {std::string(Count > 0 ? T("Enter:Open  ") : ""), (CalendarToAdd() != 0 ? T("A:Add an event  ") : "")})
				  : F("{0}{1}Z:Zone Q:Back", {std::string(Count > 0 ? "Enter " : ""), (CalendarToAdd() != 0 ? T("A:Add ") : "")});
}

void Session::DrawOneEvent()
{
	const int W = Screen_.Columns();
	const int64_t Left = Event_.StartsAt - Host_.Now();
	Screen_.Put(1, 1, F("Calendar of {0}", {(Event_.SystemId == kMainSystem ? Host_.SystemName : Event_.SystemName)}), kLabel);
	int Y = FirstRow() + 1;
	const auto Write = [&](const std::string& Text, uint8_t InAttr) {
		const std::u32string All = Decode(Text);
		for (const Line& L : Wrap(All, W - 2))
		{
			if (Y < Screen_.Rows() - 2)
			{
				Screen_.Put(1, Y++, All.substr(L.Start, L.End - L.Start), InAttr);
			}
		}
	};
	Write(Event_.Title, kBright);
	Write(When(Event_.StartsAt) + " " + ZoneName(Zone_) + ", " + (Left > 0 ? F("in {0}", {HowLong(Left)}) : T("now")), kNew);
	if (!Event_.Place.empty())
	{
		Write(Event_.Place, kNormal);
	}
	Write(F("Added by {0}", {NameAndNumber(Event_.By.Name, Event_.By.Id)}), kDim);
	++Y;
	std::string Names;
	for (const User& U : Coming_)
	{
		Names += (Names.empty() ? "" : ", ") + U.Name;
	}
	Write(Coming_.empty() ? std::string(T("Nobody has said they are coming.")) : F("Coming ({0}): {1}", {std::to_string(Coming_.size()), Names}), kNormal);
	Help_ = F("{0}{1}!:Report  Q:Back", {std::string(Event_.Mine ? (W >= 60 ? T("C:I'm not coming  ") : T("C:Not coming ")) : (W >= 60 ? T("C:I'm coming  ") : T("C:Coming "))), (CanRemove(Event_) ? T("D:Delete  ") : "")});
}

void Session::ListOffers()
{
	const std::string Find = Encode(Lowered(Decode(OfferFilter_)));
	Offers_ = Store_.Offers(User_.Id);
	std::erase_if(Offers_, [&](const Offer& O) {
		const bool bShown = Show_ == Show::All || (Show_ == Show::Mine ? O.By.Id == User_.Id : O.Wanted == (Show_ == Show::Wanted));
		return !bShown || Encode(Lowered(Decode(O.Item + "\n" + O.Price))).find(Find) == std::string::npos;
	});
	Selected_ = std::clamp(OfferIndex_, 0, std::max(0, static_cast<int>(Offers_.size()) - 1));
}

void Session::AskTrade(View V)
{
	if (V != View::FindOffer)
	{
		if (const std::string Refusal = MutedRefusal(); !Refusal.empty())
		{
			Say(Refusal, true);
			return;
		}
	}
	NameText_.clear();
	View_ = V;
}

void Session::KeyTrade(char32_t K)
{
	const bool bMoved = MoveSelection(K, static_cast<int>(Offers_.size()));
	OfferIndex_ = Selected_;
	if (bMoved)
	{
		return;
	}
	switch (Lower(K))
	{
	case key::Enter:
		if (!Offers_.empty())
		{
			Offer_ = Offers_[static_cast<size_t>(Selected_)];
			View_ = View::OneOffer;
		}
		break;
	case U's':
	case U'w':
		Offer_ = Offer{};
		Offer_.Wanted = Lower(K) == U'w';
		AskTrade(View::OfferItem);
		break;
	case U'f': AskTrade(View::FindOffer); break;
	case U'v':
		Show_ = static_cast<Show>((static_cast<int>(Show_) + 1) % 4);
		OfferIndex_ = 0;
		ListOffers();
		break;
	case key::Escape:
	case U'q':
		if (!OfferFilter_.empty())
		{
			// First back to all of them.
			OfferFilter_.clear();
			OfferIndex_ = 0;
			ListOffers();
			break;
		}
		Open(View::Main);
		break;
	default: break;
	}
}

void Session::TradeEntered(const std::string& Text)
{
	if (View_ == View::FindOffer)
	{
		OfferFilter_ = Text;
		OfferIndex_ = 0;
		Open(View::Trade);
		return;
	}
	const std::string Clean = Trim(Host_.Filter(Text));
	if (View_ == View::OfferItem)
	{
		if (Clean.empty())
		{
			Say(T("Type what it is, such as 50 metal."), true);
			return;
		}
		Offer_.Item = Clean;
		AskTrade(View::OfferPrice);
		return;
	}
	// They can wait here, and press Enter again.
	std::string Refusal = MutedRefusal();
	Refusal = Refusal.empty() ? T(Host_.WriteRefusal()) : Refusal;
	if (!Refusal.empty())
	{
		Say(Refusal, true);
		return;
	}
	const bool bAdded = Store_.AddOffer(User_.Id, Offer_.Wanted, Offer_.Item, Clean);
	if (bAdded)
	{
		Show_ = Show::All;
		OfferFilter_.clear();
		Host_.Written(0, 0);
	}
	OfferIndex_ = 0;
	Open(View::Trade);
	Say(bAdded ? T("It is on the trade board.") : F("You can have {0} at a time. Take one down first.", {std::to_string(Host_.MaxOffers)}), !bAdded);
}

void Session::KeyOneOffer(char32_t K)
{
	const bool bMine = Offer_.By.Id == User_.Id;
	switch (Lower(K))
	{
	case key::Escape:
	case U'q': Open(View::Trade); return;
	case U'a':
		if (bMine || !Device_.HasMail)
		{
			Say(bMine ? T("This is your own.") : T("This device has no mail."), true);
			return;
		}
		To_ = Offer_.By;
		SubjectText_ = Decode("Re: " + TitleOf(Offer_)).substr(0, static_cast<size_t>(Host_.MaxSubject));
		Compose(true, View::Trade);
		return;
	case U'!':
		if (bMine)
		{
			Say(T("This is your own."), true);
			return;
		}
		{
			Report Item;
			Item.Kind = Report::What::Offer;
			Item.TargetId = Offer_.Id;
			Item.AuthorId = Offer_.By.Id;
			Item.Author = Offer_.By.Name;
			Item.Place = "the trade board";
			Item.Subject = TitleOf(Offer_);
			Item.Body = Offer_.Price;
			ReportItem(Item);
		}
		return;
	case U'd':
		if (const std::string Refusal = bMine ? std::string() : !IsStaff() ? std::string(T("You can only take down your own.")) : StaffRefusal(Offer_.By.Id); !Refusal.empty())
		{
			Say(Refusal, true);
		}
		else if (!DeleteArmed_)
		{
			DeleteArmed_ = true;
			Say(T("Press D again to take it down."));
		}
		else
		{
			const bool bDeleted = Store_.DeleteOffer(Offer_.Id);
			if (bDeleted && !bMine)
			{
				Log("deleted an offer by " + NameOf(Offer_.By.Id, Offer_.By.Name) + ": " + TitleOf(Offer_));
			}
			Open(View::Trade);
			Say(bDeleted ? T("Taken down.") : T("Unable to take it down."), !bDeleted);
		}
		return;
	default: return;
	}
}

void Session::DrawTrade()
{
	static constexpr const char* Shown[] = {"everything", "for sale", "wanted", "your own"};
	const int W = Screen_.Columns();
	const bool bWide = W >= 60;
	const int Count = static_cast<int>(Offers_.size());
	Screen_.Put(1, 1, T("Trade board: ") + T(Shown[static_cast<int>(Show_)]) + (OfferFilter_.empty() ? "" : F(" with \"{0}\"", {OfferFilter_})), kLabel);
	if (Count == 0)
	{
		Screen_.Put(2, FirstRow() + 1, OfferFilter_.empty() ? T("Nothing here. Press S to sell something.") : T("Nothing like that here."), kNormal);
	}
	const int Top = ListTop(Selected_, Count);
	const int NameX = bWide ? W - 17 : W;
	const int PriceX = 6 + (NameX - 6) * 11 / 20;
	for (int i = Top; i < Count && i < Top + ListRows(); ++i)
	{
		const Offer& O = Offers_[static_cast<size_t>(i)];
		const int Y = FirstRow() + i - Top;
		const bool bSelected = i == Selected_;
		if (bSelected)
		{
			Screen_.Fill(Y, kSelected);
		}
		Screen_.Put(1, Y, O.Wanted ? T("WANT") : T("SELL"), bSelected ? kSelected : Attr(O.Wanted ? color::LightMagenta : color::LightGreen));
		Screen_.Put(6, Y, O.Item, bSelected ? kSelected : kBright, PriceX - 7);
		Screen_.Put(PriceX, Y, O.Price.empty() ? T("make an offer") : O.Price, bSelected ? kSelected : O.Price.empty() ? kDim : kNormal, NameX - PriceX - 1);
		if (bWide)
		{
			Screen_.Put(NameX, Y, O.By.Name, bSelected ? kSelected : kLabel, 16);
		}
	}
	Help_ = bWide ? T("Enter:Open  S:Sell  W:Want  F:Find  V:Show others  Q:Back") : T("Enter S:Sell W:Want F:Find V:Show Q");
}

void Session::DrawOneOffer()
{
	const bool bMine = Offer_.By.Id == User_.Id;
	Screen_.Put(1, 1, T("Trade board"), kLabel);
	int Y = FirstRow() + 1;
	const auto Row = [&](const std::string& Label, const std::string& Text, uint8_t InAttr) {
		Screen_.Put(1, Y, Label, kDim);
		const std::u32string All = Decode(Text);
		for (const Line& L : Wrap(All, Screen_.Columns() - 11))
		{
			Screen_.Put(10, Y++, All.substr(L.Start, L.End - L.Start), InAttr);
		}
		++Y;
	};
	Row(Offer_.Wanted ? T("Wanted") : T("Selling"), Offer_.Item, kBright);
	Row(Offer_.Wanted ? T("Gives") : T("Asks"), Offer_.Price.empty() ? T("Make an offer") : Offer_.Price, kNormal);
	Row(T("Player"), NameAndNumber(Offer_.By.Name, Offer_.By.Id), kNormal);
	Row(T("Until"), When(Offer_.EndsAt), kNormal);
	Help_ = bMine ? T("D:Take it down  Q:Back") : F("{0}{1}!:Report  Q:Back", {std::string(Device_.HasMail ? T("A:Answer by mail  ") : ""), (IsStaff() ? T("D:Delete  ") : "")});
	if (Screen_.Columns() < 60 && !bMine)
	{
		Help_ = F("{0}{1}!:Report Q:Back", {std::string(Device_.HasMail ? T("A:Answer ") : ""), (IsStaff() ? T("D:Delete ") : "")});
	}
}

size_t Session::MaxText() const
{
	// Every player near such a terminal gets its text, so it is kept shorter.
	return static_cast<size_t>(WritingIdle_ ? std::min(Host_.MaxIdle, Host_.MaxBody) : Host_.MaxBody);
}

void Session::StartWriting()
{
	BodyText_.clear();
	Cursor_ = 0;
	ClearBlock();
	AnchorNext_ = Overtype_ = Preview_ = false;
	Prefix_ = 0;
	HelpPage_ = 0;
	Undo_.clear();
	LastEdit_ = 0;
}

void Session::Compose(bool bMail, View Back)
{
	if (const auto B = bMail ? std::nullopt : FreshBoard(); !bMail && (!B || !CanPost(*B)))
	{
		Say(!B ? T("That board is no longer here.") : B->ReadOnly ? T("Only moderators can post here.") : T("Visitors can only read here."), true);
		return;
	}
	if (const std::string Refusal = MutedRefusal(); !Refusal.empty())
	{
		Say(Refusal, true);
		return;
	}
	StartWriting();
	WritingIdle_ = WritingAnnouncement_ = false;
	WritingMail_ = bMail;
	WriteBack_ = Back;
	ToText_.clear();
	// A reply already has who it is to, and what it is about.
	View_ = bMail && To_.Id == 0 ? View::To : SubjectText_.empty() ? View::Subject : View::Body;
}

void Session::KeyField(char32_t K)
{
	const bool bTo = View_ == View::To;
	const bool bName = View_ == View::SystemName || View_ == View::BoardName || View_ == View::ServerBoard;
	const bool bOffer = View_ == View::OfferTo;
	const bool bFind = View_ == View::FindPlayer || bOffer;
	const bool bTrade = View_ == View::OfferItem || View_ == View::OfferPrice || View_ == View::FindOffer;
	const bool bPoll = View_ == View::PollQuestion || View_ == View::PollChoice;
	const bool bEvent = View_ == View::EventTitle || View_ == View::EventWhen || View_ == View::EventPlace;
	const bool bSearch = View_ == View::Find;
	const bool bZone = View_ == View::Zone;
	std::u32string& Field = bName || bFind || bTrade || bPoll || bEvent || bSearch || bZone ? NameText_ : bTo ? ToText_ : SubjectText_;
	const int Max = bName ? 24 : bTo || bFind || bSearch ? 40 : View_ == View::PollChoice ? kMaxChoice : View_ == View::PollQuestion ? Host_.MaxSubject - 6 : Host_.MaxSubject;
	if (K == key::Escape && bZone && ZoneFirst_)
	{
		// They would rather not say, and aren't asked again.
		ZoneFirst_ = false;
		Store_.SetZoneAsked(User_.Id);
		Open(View::Main);
		ShowFirst();
		Say(T("Times stay in UTC. Z in the calendar changes it."));
	}
	else if (K == key::Escape)
	{
		Open(bSearch ? FindBack_ : bEvent || bZone ? View::Calendar : bPoll ? View::Messages : bTrade ? View::Trade : bOffer ? (GiveId_ != 0 ? View::GroupBoards : View::Move) : bFind ? View::Players : View_ == View::ServerBoard ? View::ServerBoards : bName ? View::Manage : WriteBack_ == View::Read ? View::Messages : WriteBack_ == View::ReadMail ? View::Mailbox : WriteBack_);
		Say(T("Cancelled."));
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
		if (bTrade || bPoll || bEvent)
		{
			bEvent ? EventEntered(Text) : bPoll ? PollEntered(Text) : TradeEntered(Text);
			return;
		}
		if (bSearch)
		{
			FindEntered(Text);
			return;
		}
		if (bZone)
		{
			ZoneEntered(Text);
			return;
		}
		if (bOffer)
		{
			OfferToEntered(Text);
			return;
		}
		if (bFind)
		{
			PlayerFilter_ = Text;
			Selected_ = 0;
			Open(View::Players);
			return;
		}
		if (Text.empty())
		{
			Say(bName ? T("Type a name.") : bTo ? T("Type a player's name, or their number such as #12.") : T("Type a subject."), true);
			return;
		}
		if (bName)
		{
			const std::string Name = Trim(Host_.Filter(Text));
			if (Name.empty())
			{
				Say(T("Choose another name."), true);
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
		if (const auto Found = PickPlayer(Text))
		{
			To_ = *Found;
			View_ = SubjectText_.empty() ? View::Subject : View::Body;
		}
	}
	// # and @ start the numbers of players and boards, so a name can't have them.
	else if (IsText(K) && static_cast<int>(Field.size()) < Max && !(bName && (K == U'#' || K == U'@')))
	{
		Field += K;
	}
}

std::vector<Session::Line> Session::Wrap(const std::u32string& Text, int Width, bool bCutArt)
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
			const size_t Break = bCutArt ? std::min(Text.find(U'\n', Start), Text.size()) : 0;
			if (bCutArt && std::any_of(Text.begin() + static_cast<std::ptrdiff_t>(Start), Text.begin() + static_cast<std::ptrdiff_t>(Break), IsArt))
			{
				Lines.push_back({Start, Start + static_cast<size_t>(Width)});
				if (Break == Text.size())
				{
					return Lines;
				}
				i = Break;
				Start = Break + 1;
				LastSpace = std::u32string::npos;
				continue;
			}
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

void Session::Paste(const std::string& Utf8, bool Cut)
{
	if (Closed_)
	{
		return;
	}
	const std::u32string From = Decode(Utf8);
	Status_.clear();
	// A second press only counts right after the first.
	DeleteArmed_ = ReportArmed_ = ActionArmed_ = false;
	if (IsField(View_))
	{
		// The first line that has anything.
		const std::u32string Text = ReadCodes(ImportText(From), false).Text;
		size_t i = std::min(Text.find_first_not_of(U" \n"), Text.size());
		for (; i < Text.size() && Text[i] != U'\n'; ++i)
		{
			KeyField(Text[i]);
		}
	}
	else if (View_ == View::Body)
	{
		Preview_ = false;
		Prefix_ = 0;
		HelpPage_ = 0;
		std::u32string Text = ImportText(From);
		const bool bPicture = IsAnsi(From);
		const size_t Max = MaxText();
		const size_t Room = Max - std::min(Max, BodyText_.size() - (ShiftBlock_ ? BlockText().size() : 0));
		if (bPicture && Cursor_ > 0 && BodyText_[Cursor_ - 1] != U'\n')
		{
			Text.insert(0, 1, U'\n');
		}
		if (Text.empty())
		{
			Say(T("There is no text to paste."), true);
		}
		else if (bPicture && Cut)
		{
			Say(T("That picture is too large to paste."), true);
		}
		else if (bPicture && Text.size() > Room)
		{
			// Part of a picture is no use.
			Say(F("That picture takes {0} characters. There is room for {1}.", {std::to_string(Text.size()), std::to_string(Room)}), true);
		}
		else
		{
			const bool bCut = Cut || Text.size() > Room;
			Text.resize(std::min(Text.size(), Room));
			Remember(0);
			if (ShiftBlock_ && HasBlock())
			{
				Cursor_ = BlockStart_;
				Replace(BlockStart_, BlockEnd_ - BlockStart_, Text);
			}
			else
			{
				Replace(Cursor_, 0, Text);
			}
			Cursor_ += Text.size();
			ClearBlock();
			Say(bCut ? F("Only part of it fit. There is room for {0} characters.", {std::to_string(Max)}) : bPicture ? T("Pasted. F5 shows how it will look.") : T("Pasted."), bCut);
		}
	}
	else
	{
		Say(T("Start a message first, then paste."), true);
	}
	Draw();
}

std::string Session::TakeCopied()
{
	return std::exchange(Copied_, std::string());
}

void Session::ClearBlock()
{
	BlockStart_ = BlockEnd_ = 0;
	ShiftBlock_ = false;
}

void Session::Remember(char Kind)
{
	if (Kind == 0 || Kind != LastEdit_)
	{
		if (Undo_.size() >= 30)
		{
			Undo_.erase(Undo_.begin());
		}
		Undo_.push_back({BodyText_, Cursor_});
	}
	LastEdit_ = Kind;
}

bool Session::Replace(size_t Start, size_t Count, const std::u32string& With)
{
	if (With.size() > Count && BodyText_.size() - Count + With.size() > MaxText())
	{
		Say(T("That is as long as a message can be."), true);
		return false;
	}
	BodyText_.replace(Start, Count, With);
	// The marks stay with the text they are around.
	const auto Shift = [&](size_t& At, bool bEnd) {
		if (At >= Start + Count && !(bEnd && Count == 0 && At == Start))
		{
			At = At - Count + With.size();
		}
		else if (At > Start)
		{
			At = Start;
		}
	};
	Shift(BlockStart_, false);
	Shift(BlockEnd_, true);
	return true;
}

void Session::MoveCursor(char32_t K)
{
	const auto Lines = Wrap(BodyText_, Screen_.Columns() - 1);
	const size_t Row = LineAt(Lines, Cursor_);
	// Where a line's text ends: before the space it was wrapped at.
	const auto LastColumn = [&Lines](size_t R) { return Lines[R].End - (R + 1 < Lines.size() && Lines[R].End == Lines[R + 1].Start ? 1 : 0); };
	const auto MoveTo = [&](size_t R) { Cursor_ = std::min(Lines[R].Start + (Cursor_ - Lines[Row].Start), LastColumn(R)); };
	const auto IsSpace = [this](size_t i) { return BodyText_[i] == U' ' || BodyText_[i] == U'\n'; };
	const size_t Page = static_cast<size_t>(std::max(1, Screen_.Rows() - 7));
	switch (K)
	{
	case key::Left: Cursor_ -= Cursor_ > 0 ? 1 : 0; break;
	case key::Right: Cursor_ += Cursor_ < BodyText_.size() ? 1 : 0; break;
	case key::Up: if (Row > 0) { MoveTo(Row - 1); } break;
	case key::Down: if (Row + 1 < Lines.size()) { MoveTo(Row + 1); } break;
	case key::PageUp: MoveTo(Row - std::min(Row, Page)); break;
	case key::PageDown: MoveTo(std::min(Lines.size() - 1, Row + Page)); break;
	case key::Home: Cursor_ = Lines[Row].Start; break;
	case key::End: Cursor_ = LastColumn(Row); break;
	case key::Top: Cursor_ = 0; break;
	case key::Bottom: Cursor_ = BodyText_.size(); break;
	case key::Ctrl('a'):
		while (Cursor_ > 0 && IsSpace(Cursor_ - 1)) { --Cursor_; }
		while (Cursor_ > 0 && !IsSpace(Cursor_ - 1)) { --Cursor_; }
		break;
	case key::Ctrl('f'):
		while (Cursor_ < BodyText_.size() && !IsSpace(Cursor_)) { ++Cursor_; }
		while (Cursor_ < BodyText_.size() && IsSpace(Cursor_)) { ++Cursor_; }
		break;
	default: break;
	}
}

void Session::KeyPrefixed(char32_t Prefix, char32_t K)
{
	// WordStar takes the second key with or without Ctrl.
	K = K >= 1 && K <= 26 ? U'a' + K - 1 : Lower(K);
	if (Prefix == key::Ctrl('p'))
	{
		// The colors WWIV has for Ctrl+P and a number.
		static constexpr uint8_t Colors[10] = {7, 11, 14, 5, 31, 2, 12, 9, 6, 3};
		if (K < U'0' || K > U'9')
		{
			return;
		}
		const uint8_t Want = Colors[K - U'0'];
		const uint8_t Now = ReadCodes(BodyText_.substr(0, Cursor_), false).Last;
		const auto Code = [](int N) { return Decode(std::string("|") + static_cast<char>('0' + N / 10) + static_cast<char>('0' + N % 10)); };
		const std::u32string Text = Code(Want & 15) + ((Want >> 4) != (Now >> 4) ? Code(16 + (Want >> 4)) : std::u32string());
		Remember(0);
		Cursor_ += Replace(Cursor_, 0, Text) ? Text.size() : 0;
		return;
	}
	if (Prefix == key::Ctrl('o'))
	{
		Preview_ = K == U'p';
		Scroll_ = 0;
		return;
	}
	if (Prefix == key::Ctrl('q'))
	{
		const auto Line = [this](char32_t To) {
			const size_t From = Cursor_;
			MoveCursor(To);
			const size_t Start = std::min(From, Cursor_);
			const size_t End = std::max(From, Cursor_);
			Cursor_ = From;
			Remember(0);
			Replace(Start, End - Start, std::u32string());
			Cursor_ = Start;
		};
		switch (K)
		{
		case U's': KeyBody(key::Home); break;
		case U'd': KeyBody(key::End); break;
		case U'r': KeyBody(key::Top); break;
		case U'c': KeyBody(key::Bottom); break;
		case U'y': Line(key::End); break;
		case U'h':
		case key::Back:
		case key::Delete: Line(key::Home); break;
		default: break;
		}
		return;
	}
	// Ctrl+K, for blocks and for leaving.
	const std::u32string Block = BlockText();
	switch (K)
	{
	case U'd':
	case U'x': Finish(); return;
	case U'q': KeyBody(key::Escape); return;
	case U'b':
		ShiftBlock_ = false;
		BlockStart_ = Cursor_;
		return;
	case U'k':
		ShiftBlock_ = false;
		BlockEnd_ = Cursor_;
		return;
	case U'h': ClearBlock(); return;
	case U'c':
	case U'v':
	case U'y': break;
	default: return;
	}
	if (Block.empty())
	{
		Say(T("Mark a block first, with ^KB and ^KK."), true);
		return;
	}
	if (K == U'c')
	{
		Remember(0);
		if (!Replace(Cursor_, 0, Block))
		{
			return;
		}
	}
	else
	{
		if (K == U'v' && Cursor_ >= BlockStart_ && Cursor_ <= BlockEnd_)
		{
			return;
		}
		Remember(0);
		const size_t Start = BlockStart_;
		Cursor_ = Cursor_ >= BlockEnd_ ? Cursor_ - Block.size() : std::min(Cursor_, Start);
		Replace(Start, Block.size(), std::u32string());
		ClearBlock();
		if (K == U'y')
		{
			return;
		}
		Replace(Cursor_, 0, Block);
	}
	// The new copy is the block now.
	ShiftBlock_ = false;
	BlockStart_ = Cursor_;
	BlockEnd_ = Cursor_ + Block.size();
}

void Session::KeyBody(char32_t K)
{
	const bool bAnchor = std::exchange(AnchorNext_, false);
	if (HelpPage_ > 0)
	{
		// DrawEditorKeys closes it after the last page.
		HelpPage_ = K == key::Escape ? 0 : HelpPage_ + 1;
		return;
	}
	if (Preview_ && K != key::Send)
	{
		switch (K)
		{
		case key::Up: --Scroll_; return;
		case key::Down: ++Scroll_; return;
		case key::PageUp: Scroll_ -= ListRows() - 3; return;
		case key::PageDown: Scroll_ += ListRows() - 3; return;
		default: Preview_ = false; return;
		}
	}
	if (const char32_t Prefix = std::exchange(Prefix_, 0); Prefix != 0)
	{
		if (K != key::Escape)
		{
			// Those that stand for another key were changed to it, and here the letter counts.
			static constexpr char Letters[] = "sdexrcghmvj";
			for (const char* L = Letters; *L; ++L)
			{
				K = FromWordStar(key::Ctrl(*L)) == K ? key::Ctrl(*L) : K;
			}
			KeyPrefixed(Prefix, K);
		}
		return;
	}
	const auto EraseBlock = [this] {
		const size_t Start = BlockStart_;
		Replace(Start, BlockEnd_ - Start, std::u32string());
		Cursor_ = Start;
		ClearBlock();
	};
	switch (K)
	{
	case key::Escape:
		if (!BodyText_.empty() && !DeleteArmed_)
		{
			DeleteArmed_ = true;
			Say(T("Press Esc again to throw this away."));
			return;
		}
		Open(WriteBack_ == View::Read ? View::Messages : WriteBack_ == View::ReadMail ? View::Mailbox : WriteBack_);
		Say(T("Cancelled."));
		return;
	case key::Send: Finish(); return;
	case key::Help: HelpPage_ = 1; return;
	case key::Preview: Preview_ = true; Scroll_ = 0; return;
	case key::Insert: Overtype_ = !Overtype_; return;
	case key::Ctrl('k'):
	case key::Ctrl('o'):
	case key::Ctrl('p'):
	case key::Ctrl('q'): Prefix_ = K; return;
	case key::Left:
	case key::Right:
	case key::Up:
	case key::Down:
	case key::PageUp:
	case key::PageDown:
	case key::Home:
	case key::End:
	case key::Top:
	case key::Bottom:
	case key::Ctrl('a'):
	case key::Ctrl('f'):
		LastEdit_ = 0;
		if (bAnchor && !ShiftBlock_)
		{
			ShiftBlock_ = true;
			Anchor_ = Cursor_;
		}
		else if (!bAnchor && ShiftBlock_)
		{
			ClearBlock();
		}
		MoveCursor(K);
		if (ShiftBlock_)
		{
			BlockStart_ = std::min(Anchor_, Cursor_);
			BlockEnd_ = std::max(Anchor_, Cursor_);
		}
		return;
	case key::SelectAll:
		ShiftBlock_ = true;
		Anchor_ = BlockStart_ = 0;
		Cursor_ = BlockEnd_ = BodyText_.size();
		return;
	case key::Copy:
	case key::Cut:
		if (K == key::Cut && !HasBlock())
		{
			Say(T("Select something first: hold Shift and move."), true);
			return;
		}
		Copied_ = Encode(HasBlock() ? BlockText() : BodyText_);
		Say(HasBlock() ? T("Copied.") : T("Copied all of it."));
		if (K == key::Cut)
		{
			Remember(0);
			EraseBlock();
		}
		return;
	case key::Ctrl('u'):
		if (Undo_.empty())
		{
			Say(T("There is nothing to undo."));
			return;
		}
		BodyText_ = std::move(Undo_.back().Text);
		Cursor_ = Undo_.back().Cursor;
		Undo_.pop_back();
		ClearBlock();
		LastEdit_ = 0;
		return;
	case key::Back:
	case key::Delete:
		if (ShiftBlock_ && HasBlock())
		{
			Remember(0);
			EraseBlock();
		}
		else if (K == key::Back ? Cursor_ > 0 : Cursor_ < BodyText_.size())
		{
			Remember(K == key::Back ? 'b' : 'd');
			Cursor_ -= K == key::Back ? 1 : 0;
			Replace(Cursor_, 1, std::u32string());
		}
		return;
	case key::Ctrl('t'):
	{
		const size_t From = Cursor_;
		MoveCursor(key::Ctrl('f'));
		const size_t End = std::exchange(Cursor_, From);
		Remember(0);
		Replace(From, End - From, std::u32string());
		return;
	}
	case key::Ctrl('y'):
	{
		const auto Lines = Wrap(BodyText_, Screen_.Columns() - 1);
		const size_t Row = LineAt(Lines, Cursor_);
		const size_t End = Row + 1 < Lines.size() ? Lines[Row + 1].Start : Lines[Row].End;
		Remember(0);
		Replace(Lines[Row].Start, End - Lines[Row].Start, std::u32string());
		Cursor_ = Lines[Row].Start;
		return;
	}
	case key::Ctrl('n'):
		Remember(0);
		Replace(Cursor_, 0, U"\n");
		return;
	default: break;
	}
	if (K != key::Enter && K != key::Ctrl('i') && !IsText(K))
	{
		return;
	}
	if (ShiftBlock_ && HasBlock())
	{
		Remember(0);
		EraseBlock();
	}
	else
	{
		Remember(K == key::Enter ? 0 : 't');
	}
	const std::u32string Text = K == key::Enter ? std::u32string(1, U'\n') : K == key::Ctrl('i') ? std::u32string(4, U' ') : std::u32string(1, K);
	const bool bOver = Overtype_ && IsText(K) && Cursor_ < BodyText_.size() && BodyText_[Cursor_] != U'\n';
	Cursor_ += Replace(Cursor_, bOver ? 1 : 0, Text) ? Text.size() : 0;
}

void Session::Finish()
{
	const std::string Body = TrimLines(Encode(BodyText_));
	// The filter sees the words without the codes, so a code in the middle doesn't hide one. Should it change
	// them, the colors are gone.
	const auto Filter = [this](const std::string& Text) {
		const std::string Plain = Encode(ReadCodes(Decode(Text), false).Text);
		const std::string Passed = Host_.Filter(Plain);
		return Passed == Plain ? Text : Passed;
	};
	if (const std::string Refusal = MutedRefusal(); !Refusal.empty())
	{
		Say(Refusal, true);
		return;
	}
	if (WritingIdle_)
	{
		if (!GetLook())
		{
			Say(T("You don't have the right to do that. Ask your leader."), true);
			return;
		}
		Store_.SetIdle(LookId_, Filter(Body), User_.Id);
		if (!Has(LookId_, right::Settings))
		{
			Log("changed the idle screen of " + Look_.Name);
		}
		Selected_ = 2;
		Open(View::Look);
		Say(Body.empty() ? T("The idle screens show their names again.") : T("Saved. The terminals show it now."));
		return;
	}
	if (Body.empty())
	{
		Say(T("There is nothing to send yet."), true);
		return;
	}
	if (WritingAnnouncement_)
	{
		// They may have lost the right while they were writing.
		if (Level() < level::Moderator)
		{
			Say(T("You are not a moderator."), true);
			return;
		}
		const std::string Told = Filter(Body);
		if (!Store_.Announce(User_.Id, Told))
		{
			Say(T("Unable to send that."), true);
			return;
		}
		// Whoever wrote it has seen it, but not others that came meanwhile.
		const std::vector<Announcement> All = Store_.Announcements();
		if (!All.empty() && (All.size() == 1 || Store_.SeenAnnouncement(User_.Id) >= All[1].Id))
		{
			Store_.SetSeenAnnouncement(User_.Id, All.front().Id);
		}
		const std::string Plain = Encode(ReadCodes(Decode(Told), false).Text);
		Log("told everyone: " + Plain.substr(0, Plain.find('\n')));
		Selected_ = 0;
		Open(View::Announcements);
		Say(T("Every player will see it once."));
		return;
	}
	if (const std::string Refusal = WritingMail_ ? T(Host_.WriteRefusal()) : PostRefusal(); !Refusal.empty())
	{
		// Stay here, so the text isn't lost.
		Say(Refusal, true);
		return;
	}
	const std::string Subject = Host_.Filter(Trim(Encode(SubjectText_)));
	const std::string Filtered = Filter(Body);
	const int64_t BoardId = WritingMail_ ? 0 : Boards_[static_cast<size_t>(BoardIndex_)].Id;
	const int64_t ToId = WritingMail_ ? To_.Id : 0;
	const bool bSent = WritingMail_ ? Store_.SendMail(User_.Id, ToId, Subject, Filtered) : Store_.Post(User_.Id, BoardId, Subject, Filtered, Host_.UserGroup.Key, {}, ReplyTo_);
	if (!bSent)
	{
		Say(WritingMail_ ? T("That player is not accepting your mail.") : T("Unable to post that."), true);
		return;
	}
	ItemIndex_ = 0;
	Open(WritingMail_ ? (WriteBack_ == View::Read ? View::Messages : WriteBack_ == View::Trade ? View::Trade : View::Mailbox) : View::Messages);
	if (!WritingMail_ && !Items_.empty())
	{
		// An answer isn't at the top of the list, and neither is a new message when others are pinned.
		const auto Newest = std::max_element(Items_.begin(), Items_.end(), [](const Message& A, const Message& B) { return A.Id < B.Id; });
		Selected_ = ItemIndex_ = static_cast<int>(Newest - Items_.begin());
	}
	Say(WritingMail_ ? F("Sent to {0}.", {NameAndNumber(To_.Name, To_.Id)}) : T("Posted."));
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
	case View::News: DrawNews(); break;
	case View::Announce: DrawAnnounce(); break;
	case View::Announcements: DrawAnnouncements(); break;
	case View::Found: DrawFound(); break;
	case View::Boards: DrawBoards(); break;
	case View::Messages:
	case View::Mailbox: DrawMessages(); break;
	case View::Read:
	case View::ReadMail: DrawRead(); break;
	case View::Online: DrawOnline(); break;
	case View::Calendar: DrawCalendar(); break;
	case View::OneEvent: DrawOneEvent(); break;
	case View::Trade: DrawTrade(); break;
	case View::OneOffer: DrawOneOffer(); break;
	case View::Network: DrawNetwork(); break;
	case View::Manage: DrawManage(); break;
	case View::Carry: DrawCarry(); break;
	case View::Members: DrawMembers(); break;
	case View::Look: DrawLook(); break;
	case View::Staff: DrawStaff(); break;
	case View::Reports: DrawReports(); break;
	case View::OneReport: DrawOneReport(); break;
	case View::Players: DrawPlayers(); break;
	case View::OnePlayer: DrawOnePlayer(); break;
	case View::Log: DrawLog(); break;
	case View::ServerBoards: DrawServerBoards(); break;
	case View::Move: DrawMove(); break;
	case View::GroupBoards: DrawGroupBoards(); break;
	case View::MemberRights: DrawMemberRights(); break;
	case View::To:
	case View::Subject:
	case View::SystemName:
	case View::BoardName:
	case View::FindPlayer:
	case View::OfferTo:
	case View::OfferItem:
	case View::OfferPrice:
	case View::FindOffer:
	case View::PollQuestion:
	case View::PollChoice:
	case View::EventTitle:
	case View::EventWhen:
	case View::EventPlace:
	case View::Find:
	case View::Zone:
	case View::ServerBoard: DrawField(); break;
	case View::Body: DrawBody(); break;
	}
	Screen_.Put(1, Screen_.Rows() - 2, Status_, Attr(StatusIsError_ ? color::LightRed : color::LightGreen));
	Screen_.Fill(Screen_.Rows() - 1, kBar);
	// The keys stand out: what is before a colon, or a letter on its own.
	const std::u32string Help = Decode(Help_);
	for (size_t Start = 0; Start < Help.size();)
	{
		const size_t End = std::min(Help.find(U' ', Start), Help.size());
		const size_t Colon = Help.find(U':', Start);
		const size_t Key = Colon < End ? Colon : End == Start + 1 ? End : Start;
		Screen_.Put(1 + static_cast<int>(Start), Screen_.Rows() - 1, Help.substr(Start, Key - Start), Attr(color::Yellow, color::Blue));
		Screen_.Put(1 + static_cast<int>(Key), Screen_.Rows() - 1, Help.substr(Key, End - Key), kBar);
		Start = End + 1;
	}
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
	Screen_.Put(1, 1, T("Boards on the network"), kLabel);
	const int Count = static_cast<int>(Systems_.size());
	const int Top = ListTop(Selected_, Count);
	for (int i = Top; i < Count && i < Top + ListRows(); ++i)
	{
		const System& S = Systems_[static_cast<size_t>(i)];
		const std::string Access = S.Id == System_.Id ? T("connected") : S.Id == kMainSystem ? T("everyone") : IsMember(S) ? T("yours")
			: S.Access == Visitors::None ? T("members only") : S.Access == Visitors::Read ? T("visitors read") : T("visitors post");
		DrawRow(FirstRow() + i - Top, i == Selected_, "@" + std::to_string(S.Id) + " " + S.Name, Access, CanEnter(S) ? kBright : kDim);
	}
	Help_ = T("Enter:Connect  !:Report  Q:Back");
}

void Session::DrawManage()
{
	Screen_.Put(1, 1, F("Run the {0} board", {Host_.UserGroup.Name}), kLabel);
	if (!Own_)
	{
		DrawRow(FirstRow(), Selected_ == 0, T("Start a board"), "", kBright);
		DrawMoves(FirstRow() + 1, 1);
		if (Selected_ == 0)
		{
			Help_ = T("Enter:Start  Q:Back");
		}
		return;
	}
	int Used = 0;
	for (const Board& B : OwnBoards_)
	{
		Used += B.Messages;
	}
	const std::string Space = Host_.MaxGroupMessages > 0 ? F("{0} of {1} messages", {std::to_string(Used), std::to_string(Host_.MaxGroupMessages)}) : F("{0} messages", {std::to_string(Used)});
	if (Screen_.Columns() >= 60)
	{
		Screen_.Put(Screen_.Columns() - 1 - static_cast<int>(Decode(Space).size()), 1, Space, kDim);
	}
	const auto Offered = std::count_if(Moves_.begin(), Moves_.end(), [](const MoveItem& M) { return M.Kind == MoveItem::What::TakeOver || M.Kind == MoveItem::What::Bring; });
	static const char* Access[] = {"may not enter", "may read", "may read and post"};
	const int Count = kManageRows + static_cast<int>(OwnBoards_.size());
	const int Top = ListTop(Selected_, Count);
	for (int i = Top; i < Count && i < Top + ListRows(); ++i)
	{
		const int Y = FirstRow() + i - Top;
		const bool bSelected = i == Selected_;
		switch (i)
		{
		case 0: DrawRow(Y, bSelected, T("Name"), Own_->Name, kNormal); break;
		case 1: DrawRow(Y, bSelected, T("Visitors"), T(Access[static_cast<int>(Own_->Access)]), kNormal); break;
		case 2: DrawRow(Y, bSelected, T("Add a board"), "", kNormal); break;
		case 3: DrawRow(Y, bSelected, T("Network boards"), F("{0} on offer", {std::to_string(NetworkBoards_.size())}), kNormal); break;
		case 4: DrawRow(Y, bSelected, T("Members"), T("what each may do"), kNormal); break;
		case 5: DrawRow(Y, bSelected, T("Look of its terminals"), T("colors and idle screen"), kNormal); break;
		case 6: DrawRow(Y, bSelected, T("Move or close it"), Offered > 0 ? F("{0} offered to you", {std::to_string(Offered)}) : "", kNormal); break;
		default:
		{
			const Board& B = OwnBoards_[static_cast<size_t>(i - kManageRows)];
			DrawRow(Y, bSelected, B.Name, std::string(B.MembersOnly ? T("members only") : B.Shared ? T("shared") : T("not shared")) + (B.ReadOnly ? T(", you post") : ""), kBright);
		}
		}
	}
	const std::string Log = !Host_.HasGroupLog ? "" : Store_.LogReports(Own_->Id) ? T("L:Stop reports  ") : T("L:Daily reports  ");
	Help_ = Selected_ < kManageRows ? F("Enter:Change  {0}Q:Back", {Log}) : std::string(T("S:Share R:Read-only D:Delete Q:Back"));
}

void Session::DrawMembers()
{
	Screen_.Put(1, 1, F("Members of the {0}", {Host_.UserGroup.Name}), kLabel);
	const int Count = static_cast<int>(Members_.size());
	const int Top = ListTop(Selected_, Count);
	for (int i = Top; i < Count && i < Top + ListRows(); ++i)
	{
		const Member& Item = Members_[static_cast<size_t>(i)];
		std::string Text = Item.Leader ? T("leader") : "";
		for (const RightInfo& R : kRights)
		{
			if (!Item.Leader && (Item.Rights & R.Bit) != 0)
			{
				Text += (Text.empty() ? "" : ", ") + T(R.Short);
			}
		}
		DrawRow(FirstRow() + i - Top, i == Selected_, NameAndNumber(Item.Who.Name, Item.Who.Id), Text, kBright);
	}
	if (Status_.empty())
	{
		Say(T("Members appear here once they have logged on."));
	}
	Help_ = T("Enter:Rights  Q:Back");
}

void Session::DrawLook()
{
	Screen_.Put(1, 1, F("Terminals of {0}", {Look_.Name}), kLabel);
	DrawRow(FirstRow(), Selected_ == 0, T("Lights and sign"), T(GetGlow(Look_.Color).Name), kNormal);
	DrawRow(FirstRow() + 1, Selected_ == 1, T("Trim"), Look_.Color2 < 0 ? T("Copper") : T(GetGlow(Look_.Color2).Name), kNormal);
	DrawRow(FirstRow() + 2, Selected_ == 2, T("Idle screen"), Look_.Idle.empty() ? T("their names") : T("your own text"), kNormal);
	Help_ = T("Enter:Change  Q:Back");
}

void Session::DrawMemberRights()
{
	Screen_.Put(1, 1, F("What {0} may do", {NameAndNumber(Member_.Who.Name, Member_.Who.Id)}), kLabel);
	for (int i = 0; i < kRightCount; ++i)
	{
		const bool bOn = Member_.Leader || (Member_.Rights & kRights[i].Bit) != 0;
		const int Y = FirstRow() + i;
		const bool bSelected = i == Selected_;
		if (bSelected)
		{
			Screen_.Fill(Y, kSelected);
		}
		Screen_.Put(1, Y, std::string(bOn ? "[x] " : "[ ] ") + T(kRights[i].Text), bSelected ? kSelected : bOn ? kBright : kNormal);
	}
	Help_ = T("Enter:Give or take away  Q:Back");
}

void Session::DrawCarry()
{
	Screen_.Put(1, 1, T("Network boards to carry on yours"), kLabel);
	const int Count = static_cast<int>(NetworkBoards_.size());
	if (Count == 0)
	{
		Screen_.Put(2, FirstRow() + 1, T("Nobody else shares a board yet."), kNormal);
	}
	const int Top = ListTop(Selected_, Count);
	for (int i = Top; i < Count && i < Top + ListRows(); ++i)
	{
		const Board& B = NetworkBoards_[static_cast<size_t>(i)];
		DrawRow(FirstRow() + i - Top, i == Selected_, (B.Carried ? "[x] " : "[ ] ") + B.Name, F("from {0}", {B.SystemName}), B.Carried ? kBright : kNormal);
	}
	Help_ = T("Enter:Carry or drop  Q:Back");
}

void Session::DrawMain()
{
	const std::vector<MenuItem> Items = Menu();
	const int Left = std::max(2, Screen_.Columns() / 2 - 16);
	int Y = FirstRow();
	Screen_.Put(1, 1, Banner_, Attr(color::LightGreen));
	const std::u32string Notice = Decode(T(Host_.Notice));
	const std::vector<Line> NoticeLines = Notice.empty() ? std::vector<Line>() : Wrap(Notice, Screen_.Columns() - 4);
	// The notice can be a warning, so the names make room for it.
	const int Spare = Screen_.Rows() - 2 - FirstRow() - static_cast<int>(Items.size()) - (Notice.empty() ? 0 : 1 + static_cast<int>(NoticeLines.size()));
	if (Screen_.Rows() >= 18 && Spare >= 4)
	{
		Y = FirstRow() + std::clamp(Screen_.Rows() / 2 - 7 - FirstRow(), 0, Spare - 4);
		Screen_.Put(Left, Y, System_.Name, System_.Id == kMainSystem ? kBright : Attr(GetGlow(System_.Color).Text));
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
			Screen_.Put(X + 1, Y, F("{0} new", {std::to_string(Items[i].New)}), kNew);
		}
		++Y;
	}
	if (!Notice.empty())
	{
		++Y;
		for (const Line& L : NoticeLines)
		{
			if (Y < Screen_.Rows() - 2)
			{
				Screen_.Put(2, Y++, Notice.substr(L.Start, L.End - L.Start), Attr(color::LightRed));
			}
		}
	}
	Help_ = T("Enter:Open  Esc:Leave");
	MenuKey_ = Selected_ < static_cast<int>(Items.size()) ? Items[static_cast<size_t>(Selected_)].Key : 0;
}

void Session::DrawBoards()
{
	const int W = Screen_.Columns();
	const int Count = static_cast<int>(Boards_.size());
	if (Count == 0)
	{
		Screen_.Put(2, FirstRow(), T("There are no boards here."), kNormal);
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
		const std::string New = B.Unread > 0 ? F("{0} new", {std::to_string(B.Unread)}) : std::to_string(B.Messages);
		Screen_.Put(NameWidth + 3, Y, New, bSelected ? kSelected : B.Unread > 0 ? kNew : kDim, 8);
		if (W >= 60)
		{
			Screen_.Put(NameWidth + 13, Y, bFromNetwork ? F("Network board from {0}", {B.SystemName}) : B.Description, bSelected ? kSelected : kNormal);
		}
	}
	Help_ = Has(System_.Id, right::Boards) || (System_.Id == kMainSystem && Level() >= level::Sysop) ? T("Enter:Open  F:Find  A:Add a board  Q:Back") : T("Enter:Open  F:Find  Q:Back");
}

void Session::DrawMessages()
{
	const bool bMail = View_ == View::Mailbox;
	const int W = Screen_.Columns();
	const int Count = static_cast<int>(Items_.size());
	Screen_.Put(1, 1, bMail ? T("Private mail") : Boards_[static_cast<size_t>(BoardIndex_)].Name, kLabel);
	if (Count == 0)
	{
		Screen_.Put(2, FirstRow() + 1, bMail ? T("You have no mail.") : CanPost(Boards_[static_cast<size_t>(BoardIndex_)]) ? T("Nobody has posted here yet. Press P to start.") : T("Nobody has posted here yet."), kNormal);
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
		if (Item.Kept)
		{
			Screen_.Put(2, Y, bMail ? "S" : "P", bSelected ? kSelected : kBright);
		}
		Screen_.Put(4, Y, Item.Author, bSelected ? kSelected : kLabel, AuthorWidth);
		const int SubjectX = 5 + AuthorWidth;
		const int DateX = W >= 60 ? W - 17 : W;
		// Answers are under what they answer, which has their number.
		const auto Same = [this, &Item](int Other) { return Item.Thread != 0 && Items_[static_cast<size_t>(Other)].Thread == Item.Thread; };
		const bool bAnswer = i > 0 && Same(i - 1);
		int Answers = 0;
		while (!bAnswer && i + Answers + 1 < Count && Same(i + Answers + 1))
		{
			++Answers;
		}
		Screen_.Put(SubjectX, Y, (bAnswer ? "  " : Answers > 0 ? "(+" + std::to_string(Answers) + ") " : "") + Item.Subject, bSelected ? kSelected : Item.Unread ? kBright : kNormal, DateX - SubjectX - 1);
		if (DateX < W)
		{
			Screen_.Put(DateX, Y, When(Item.PostedAt), bSelected ? kSelected : kDim, 16);
		}
	}
	const std::string Write = bMail ? T("W:Write") : !CanPost(Boards_[static_cast<size_t>(BoardIndex_)]) ? "" : W >= 60 ? T("P:Post a new message") : T("P:Post");
	Help_ = F("{0}{1}Enter:Read  N:Next unread  F:Find  Q:Back", {Write, (Write.empty() ? "" : "  ")});
	if (!bMail && !Write.empty())
	{
		Help_ = W >= 60 ? T("P:Post a message  V:Start a poll  Enter:Read  N:Next unread  F:Find  Q:Back") : T("P:Post V:Poll N:Next unread F:Find Q:Back");
	}
}

void Session::DrawRead()
{
	const bool bMail = View_ == View::ReadMail;
	const int W = Screen_.Columns();
	int X = Screen_.Put(1, 1, T("From "), kDim);
	X = Screen_.Put(X, 1, NameAndNumber(Current_.Author, Current_.AuthorId), kLabel, W - 20);
	const std::string Posted = When(Current_.PostedAt);
	const int WhenX = W - 1 - static_cast<int>(Decode(Posted).size());
	Screen_.Put(WhenX > X ? WhenX : X + 1, 1, Posted, kDim);
	Screen_.Put(1, 2, Current_.Subject, kBright);

	if (Poll_)
	{
		DrawPoll();
	}
	else
	{
		DrawMessage(Decode(Current_.Body));
	}
	const std::string Keep = bMail ? T("K:Save ") : CanDelete(Boards_[static_cast<size_t>(BoardIndex_)]) ? T("K:Pin ") : "";
	Help_ = W >= 60 ? F("{0}{1}D:Delete B:Block !:Report Q:Back", {(bMail ? T("N:Newer P:Older R:Reply ") : T("N:Newer P:Older R:Reply M:Mail author ")), Keep})
					: (bMail ? T("N P R:Reply ") : T("N P R:Reply M:Mail ")) + Keep + (!bMail && !Keep.empty() ? T("D:Del B ! Q") : T("D:Del B !:Report Q"));
	if (Poll_ && !Poll_->Ended)
	{
		const std::string Last = std::to_string(Poll_->Choices.size());
		Help_ = W >= 60 ? F("1-{0}:Vote  N P R:Reply M:Mail author {1}D:Delete B:Block !:Report Q:Back", {Last, Keep}) : F("1-{0}:Vote N P R M {1}D B !:Report Q:Back", {Last, (Keep.empty() ? "" : "K ")});
	}
}

void Session::DrawOnline()
{
	Screen_.Put(1, 1, T("Using the board now"), kLabel);
	int Y = FirstRow() + 1;
	for (const User& U : Host_.Online())
	{
		if (Y >= Screen_.Rows() - 2)
		{
			break;
		}
		Screen_.Put(2, Y++, NameAndNumber(U.Name, U.Id), U.Id == User_.Id ? kBright : kNormal);
	}
	Help_ = T("Q:Back");
}

void Session::DrawField()
{
	const bool bTo = View_ == View::To;
	const bool bServer = View_ == View::ServerBoard;
	const bool bOffer = View_ == View::OfferTo;
	const bool bFind = View_ == View::FindPlayer || bOffer;
	const bool bName = View_ == View::SystemName || View_ == View::BoardName || bServer || bFind;
	const bool bTrade = View_ == View::OfferItem || View_ == View::OfferPrice || View_ == View::FindOffer;
	const bool bPoll = View_ == View::PollQuestion || View_ == View::PollChoice;
	const bool bEvent = View_ == View::EventTitle || View_ == View::EventWhen || View_ == View::EventPlace;
	const bool bSearch = View_ == View::Find;
	const bool bZone = View_ == View::Zone;
	if (bZone)
	{
		Screen_.Put(1, 1, F("Time zone: {0}", {ZoneName(Zone_)}), kLabel);
		Screen_.Put(1, 3, T("Your time zone, as hours from UTC:"), kNormal);
		Screen_.Put(1, 6, T("Such as -6, +1 or +5:30. Or nothing."), kDim);
		Screen_.Put(1, 7, ZoneFirst_ ? T("Z in the calendar changes it later.") : T("Change it when your clocks change."), kDim);
		Screen_.Put(1, 9, F("In UTC it is now {0}.", {Host_.FormatTime(Host_.Now())}), kDim);
	}
	else if (bSearch)
	{
		Screen_.Put(1, 1, FindBack_ == View::Mailbox ? T("Find private mail") : F("Find messages on {0}", {System_.Name}), kLabel);
		Screen_.Put(1, 3, T("Part of the subject, the text or a name:"), kNormal);
	}
	else if (bEvent)
	{
		Screen_.Put(1, 1, View_ == View::EventTitle ? F("Add to the calendar of {0}", {Event_.SystemName}) : Event_.Title, kLabel);
		Screen_.Put(1, 3, View_ == View::EventTitle ? T("What is it?") : View_ == View::EventWhen ? F("When, in {0}?", {ZoneName(Zone_)}) : T("Where, and what to bring (or nothing):"), kNormal);
		if (View_ == View::EventWhen)
		{
			Screen_.Put(1, 6, T("Such as 18:00, or 12-24 18:00."), kDim);
			Screen_.Put(1, 7, T("Or from now: 30m, 2h or 3d."), kDim);
			Screen_.Put(1, 9, F("It is now {0}.", {When(Host_.Now())}), kDim);
		}
		else if (View_ == View::EventPlace)
		{
			Screen_.Put(1, 6, F("{0} {1}, in {2}", {When(Event_.StartsAt), ZoneName(Zone_), HowLong(Event_.StartsAt - Host_.Now())}), kDim);
		}
	}
	else if (bPoll)
	{
		const bool bChoice = View_ == View::PollChoice;
		Screen_.Put(1, 1, bChoice ? Encode(SubjectText_) : F("Start a poll in {0}", {Boards_[static_cast<size_t>(BoardIndex_)].Name}), kLabel);
		Screen_.Put(1, 3, !bChoice ? T("What do you want to ask?") : NewChoices_.size() >= kMaxChoices ? T("Press Enter to post it.") : F("Choice {0}{1}", {std::to_string(NewChoices_.size() + 1), (NewChoices_.size() >= 2 ? T(" (or nothing, to post it):") : ":")}), kNormal);
		for (size_t i = 0; bChoice && i < NewChoices_.size() && 6 + static_cast<int>(i) < Screen_.Rows() - 2; ++i)
		{
			Screen_.Put(2, 6 + static_cast<int>(i), std::to_string(i + 1) + "  " + NewChoices_[i], kNormal);
		}
	}
	else if (bTrade)
	{
		Screen_.Put(1, 1, View_ == View::FindOffer ? T("Trade board") : View_ == View::OfferPrice ? TitleOf(Offer_) : Offer_.Wanted ? T("Something you want") : T("Something to sell"), kLabel);
		Screen_.Put(1, 3, View_ == View::FindOffer ? T("Part of what it is called:") : View_ == View::OfferItem ? T("What, and how much of it:") : Offer_.Wanted ? T("What you give for it (or nothing):") : T("What you ask for it (or nothing):"), kNormal);
	}
	else
	{
		Screen_.Put(1, 1, bOffer ? (GiveId_ != 0 ? T("Give it to a group") : T("Offer your board")) : bFind ? T("Players") : bServer ? T("The server's boards") : bName ? F("Run the {0} board", {Host_.UserGroup.Name}) : WritingMail_ ? T("Write private mail") : F("Post to {0}", {Boards_[static_cast<size_t>(BoardIndex_)].Name}), kLabel);
		Screen_.Put(1, 3, bOffer ? (GiveId_ != 0 ? T("A player in that group:") : T("Its leader (name, or number like #12):")) : bFind ? T("Part of a name, or a number like #12:") : bServer ? T("Name of the board:") : View_ == View::SystemName ? T("Name of your board on the network:") : bName ? T("Name of the new board:") : bTo ? T("To (name, or a number such as #12):") : T("Subject:"), kNormal);
	}
	const std::u32string& Field = bName || bTrade || bPoll || bEvent || bSearch || bZone ? NameText_ : bTo ? ToText_ : SubjectText_;
	// Keep the end of the text in view.
	const size_t Width = static_cast<size_t>(Screen_.Columns() - 3);
	const size_t Start = Field.size() > Width ? Field.size() - Width : 0;
	Screen_.CursorX = Screen_.Put(1, 4, Field.substr(Start), kBright);
	Screen_.CursorY = 4;
	Help_ = bZone && ZoneFirst_ ? T("Enter:Save  Esc:No, use UTC") : T("Enter:Next  Esc:Cancel");
}

void Session::DrawStyled(int X, int Y, const Styled& Text, size_t Start, size_t End, size_t SelectStart, size_t SelectEnd)
{
	for (size_t i = Start; i < End; ++i)
	{
		X = Screen_.Put(X, Y, Text.Text.substr(i, 1), i >= SelectStart && i < SelectEnd ? kSelected : Text.Attrs[i]);
	}
}

void Session::DrawMessage(const std::u32string& Raw)
{
	const int W = Screen_.Columns();
	const Styled Text = ReadCodes(Raw, false);
	// A picture as wide as the screen gets all of it.
	const bool bArt = std::any_of(Text.Text.begin(), Text.Text.end(), IsArt);
	const int Margin = bArt ? 0 : 1;
	const auto Lines = Wrap(Text.Text, W - 2 * Margin, true);
	const int Count = static_cast<int>(Lines.size());
	const int Rows = Screen_.Rows() - 6;
	Scroll_ = std::clamp(Scroll_, 0, std::max(0, Count - Rows));
	for (int i = 0; i < Rows && i + Scroll_ < Count; ++i)
	{
		const Line& L = Lines[static_cast<size_t>(i + Scroll_)];
		DrawStyled(Margin, 4 + i, Text, L.Start, L.End);
	}
	if (Status_.empty() && Scroll_ + Rows < Count)
	{
		Say(T("More below."));
	}
}

void Session::DrawEditorKeys()
{
	// Each is at most 38 wide, for a tablet. The ones most needed are first.
	static constexpr const char* Keys[] = {
		"F2 or ^KD   Send",
		"Esc or ^KQ  Throw away",
		"F5 or ^OP   Show how it will look",
		"F3          WordStar or modern keys",
		"(^ means hold Ctrl)",
		"Shift+moves Select",
		"^C ^X ^V    Copy, cut, paste *",
		"^Z ^A       Undo, select all *",
		"^Ins        Copy",
		"Shift+Ins   Paste",
		"Shift+Del   Cut",
		"^P 0 to 9   Color",
		"^E ^X       Up, down",
		"^S ^D       Left, right",
		"^A ^F       Word left, word right",
		"^R ^C       Page up, page down",
		"^QS ^QD     Start, end of line",
		"^QR ^QC     Start, end of text",
		"^G ^T ^Y    Delete letter, word, line",
		"^QY         Delete to end of line",
		"^U ^N       Undo, new line",
		"^V or Ins   Insert or type over",
		"^KB ^KK     Mark start, end of block",
		"^KC ^KV     Copy, move block here",
		"^KY ^KH     Delete, unmark block",
		"* Modern keys only",
	};
	const int Count = static_cast<int>(std::size(Keys));
	const int Columns = std::max(1, Screen_.Columns() / 40);
	const int Rows = Screen_.Rows() - 5;
	const int Page = Columns * Rows;
	const int First = (HelpPage_ - 1) * Page;
	if (First >= Count)
	{
		HelpPage_ = 0;
		return;
	}
	Screen_.Put(1, 1, T("Keys for writing"), kLabel);
	for (int i = First; i < Count && i < First + Page; ++i)
	{
		Screen_.Put(1 + (i - First) / Rows * 40, 3 + (i - First) % Rows, T(Keys[i]), kNormal);
	}
	Help_ = First + Page < Count ? T("Enter:More  Esc:Back") : T("Enter:Back");
}

void Session::DrawBody()
{
	const int W = Screen_.Columns();
	if (HelpPage_ > 0)
	{
		DrawEditorKeys();
		if (HelpPage_ > 0)
		{
			return;
		}
	}
	const std::string Where = WritingAnnouncement_ ? T("To all players") : WritingIdle_ ? F("Idle screen of {0}", {Look_.Name}) : WritingMail_ ? F("To {0}", {NameAndNumber(To_.Name, To_.Id)}) : F("Post to {0}", {Boards_[static_cast<size_t>(BoardIndex_)].Name});
	Screen_.Put(1, 1, Preview_ ? T("How it will look") : Where, kLabel);
	Screen_.Put(1, 2, SubjectText_, kBright);
	if (Preview_ && WritingIdle_)
	{
		if (const Screen Idle = DrawIdle(Encode(BodyText_), Device_.Name, false); Idle.Columns() <= W && Idle.Rows() <= Screen_.Rows() - 5)
		{
			for (int Y = 0; Y < Idle.Rows(); ++Y)
			{
				for (int X = 0; X < Idle.Columns(); ++X)
				{
					Screen_.Put((W - Idle.Columns()) / 2 + X, 3 + Y, std::u32string(1, Idle.At(X, Y).Ch), Idle.At(X, Y).Attr);
				}
			}
			Help_ = T("F2:Save  Esc:Keep writing");
			return;
		}
	}
	if (Preview_)
	{
		DrawMessage(BodyText_);
		Help_ = T("F2:Send  Esc:Keep writing");
		return;
	}
	const auto Lines = Wrap(BodyText_, W - 1);
	const Styled Text = ReadCodes(BodyText_, true);
	const int Rows = Screen_.Rows() - 6;
	const int CursorRow = static_cast<int>(LineAt(Lines, Cursor_));
	const int Top = std::max(0, CursorRow - Rows + 1);
	for (int i = 0; i < Rows && i + Top < static_cast<int>(Lines.size()); ++i)
	{
		const Line& L = Lines[static_cast<size_t>(i + Top)];
		DrawStyled(0, 4 + i, Text, L.Start, L.End, HasBlock() ? BlockStart_ : 0, HasBlock() ? BlockEnd_ : 0);
	}
	const int Column = static_cast<int>(Cursor_ - Lines[static_cast<size_t>(CursorRow)].Start);
	Screen_.CursorX = std::min(W - 1, Column);
	Screen_.CursorY = 4 + CursorRow - Top;
	if (W >= 60)
	{
		const std::string Info = F("{0}  Line {1}  Col {2}  {3}/{4}", {std::string(Overtype_ ? T("Type over") : T("Insert")), std::to_string(CursorRow + 1), std::to_string(Column + 1), std::to_string(BodyText_.size()), std::to_string(MaxText())});
		Screen_.Put(W - 1 - static_cast<int>(Info.size()), 1, Info, kDim);
	}
	if (Prefix_ != 0)
	{
		Status_ = std::string("^") + static_cast<char>('A' + Prefix_ - 1);
		StatusIsError_ = false;
	}
	Help_ = W >= 60 ? T("F2:Send  F1:Keys  F5:Preview  Esc:Cancel") : T("F2:Send F1:Keys F5:Look Esc:Cancel");
	if (WritingIdle_)
	{
		Help_ = W >= 60 ? T("F2:Save  F1:Keys  F5:Preview  Esc:Cancel") : T("F2:Save F1:Keys F5:Look Esc:Cancel");
	}
}

// ------------------------------------------------------------------------------------- The server's staff

std::string Session::Until(int64_t Time) const
{
	return Time >= kForever ? T("for good") : F("until {0}", {When(Time)});
}

std::string Session::MutedRefusal()
{
	if (const std::string Reason = T(Host_.ReadOnlyReason()); !Reason.empty())
	{
		return Reason;
	}
	const int64_t Time = Store_.GetStanding(User_.Id).MutedUntil;
	return Time == 0 ? std::string() : F("You are muted {0}.", {Until(Time)});
}

std::string Session::StaffRefusal(int64_t UserId)
{
	const int Mine = Level();
	if (Mine < level::Moderator)
	{
		return T("You are not a moderator.");
	}
	if (UserId == User_.Id)
	{
		return T("You can't do that to yourself.");
	}
	return Store_.GetStanding(UserId).AccountLevel >= Mine ? T("Only for players below your own level.") : std::string();
}

int Session::ViewLevel() const
{
	switch (View_)
	{
	case View::Staff:
	case View::Reports:
	case View::OneReport:
	case View::Players:
	case View::OnePlayer:
	case View::FindPlayer:
	case View::Log: return level::Moderator;
	case View::ServerBoards:
	case View::GroupBoards:
	case View::ServerBoard: return level::Sysop;
	case View::OfferTo: return GiveId_ != 0 ? level::Sysop : level::Player;
	default: return level::Player;
	}
}

bool Session::CheckStanding()
{
	const Standing Mine = Store_.GetStanding(User_.Id);
	if (Mine.BannedUntil != 0)
	{
		Closed_ = true;
		return false;
	}
	if (Mine.Level < ViewLevel())
	{
		Open(View::Main);
		Say(T("You may no longer use that."), true);
		Draw();
	}
	return true;
}

void Session::ReportItem(const Report& Item)
{
	if (!ReportArmed_)
	{
		ReportArmed_ = true;
		Say(Item.Kind == Report::What::Mail ? T("Press ! again to let moderators read it.") : T("Press ! again to report it."));
		return;
	}
	switch (Store_.AddReport(User_.Id, Item))
	{
	case ReportResult::Sent:
		Say(T("Thank you. The moderators will see it."));
		Host_.Reported();
		break;
	case ReportResult::Already: Say(T("You have already reported this.")); break;
	case ReportResult::Settled: Say(T("A moderator has already looked at it.")); break;
	case ReportResult::TooMany: Say(T("You have reported a lot. Try later."), true); break;
	case ReportResult::Failed: Say(T("Unable to report it."), true); break;
	}
}

bool Session::CanSettle(const Report& Item)
{
	// A moderator doesn't judge themselves, or the others. A sysop may, or nobody could.
	return Level() >= level::Sysop || (IsStaff() && (Item.AuthorId == 0 || StaffRefusal(Item.AuthorId).empty()));
}

void Session::KeyStaff(char32_t K)
{
	if (MoveSelection(K, Level() >= level::Sysop ? 6 : 3))
	{
		return;
	}
	if (K == key::Escape || Lower(K) == U'q')
	{
		Open(View::Main);
	}
	else if (K == key::Enter)
	{
		if (Selected_ == 5)
		{
			const bool bOk = Host_.Backup();
			Say(bOk ? T("Everything has been copied.") : T("Unable to copy it. See the server's log."), !bOk);
			return;
		}
		static constexpr View Views[] = {View::Reports, View::Players, View::Log, View::ServerBoards, View::GroupBoards};
		const View Next = Views[Selected_];
		PlayerFilter_.clear();
		Selected_ = 0;
		Open(Next);
	}
}

void Session::KeyReports(char32_t K)
{
	if (MoveSelection(K, static_cast<int>(Reports_.size())))
	{
		return;
	}
	if (K == key::Escape || Lower(K) == U'q')
	{
		Selected_ = 0;
		Open(View::Staff);
	}
	else if (K == key::Enter && !Reports_.empty())
	{
		Report_ = Reports_[static_cast<size_t>(Selected_)];
		ReportRow_ = Selected_;
		Scroll_ = 0;
		Open(View::OneReport);
	}
}

void Session::BackToReports()
{
	Selected_ = ReportRow_;
	Open(View::Reports);
}

void Session::KeyOneReport(char32_t K)
{
	const bool bLook = Report_.Kind == Report::What::Look;
	const char32_t C = Lower(K);
	switch (C)
	{
	case key::Up: --Scroll_; return;
	case key::Down: ++Scroll_; return;
	case key::PageUp: Scroll_ -= ListRows() - 3; return;
	case key::PageDown: Scroll_ += ListRows() - 3; return;
	case key::Escape:
	case U'q': BackToReports(); return;
	case U'p':
		if (Report_.AuthorId != 0)
		{
			OpenPlayer(Report_.AuthorId, View::OneReport);
		}
		return;
	case U'd':
	case U'l':
	case U'n': break;
	default: return;
	}
	if ((C == U'd' && Report_.Kind == Report::What::Mail) || (C == U'n' && !bLook))
	{
		return;
	}
	if (!CanSettle(Report_))
	{
		Say(T("Only a sysop can settle this one."), true);
		return;
	}
	const std::string About = Report_.AuthorId != 0 ? NameOf(Report_.AuthorId, Report_.Author) + ", " + Report_.Place : Report_.Place;
	if (C == U'l')
	{
		if (Store_.CloseReport(Report_.Id))
		{
			Log("left as it is, after a report: " + About + ": " + Report_.Subject);
		}
		BackToReports();
		Say(T("Left as it is."));
		return;
	}
	if (C == U'd' && !bLook && Report_.AuthorId != User_.Id)
	{
		if (const std::string Refusal = StaffRefusal(Report_.AuthorId); !Refusal.empty())
		{
			Say(Refusal, true);
			return;
		}
	}
	if (C == U'n')
	{
		const auto S = Store_.GetSystem(Report_.TargetId);
		const bool bOk = S && S->Id != kMainSystem && Store_.UpdateSystem(S->Id, "Board " + std::to_string(S->Id), S->Access);
		if (bOk)
		{
			Log("took away the name of " + About + ": " + Report_.Subject);
		}
		// Still open, as the idle screen may have to go too.
		Say(bOk ? T("The name is gone. D clears its screen.") : T("Unable to do that."), !bOk);
		return;
	}
	if (!DeleteArmed_)
	{
		DeleteArmed_ = true;
		Say(bLook ? T("Press D again to clear the idle screen.") : T("Press D again to delete it for good."));
		return;
	}
	if (bLook)
	{
		Store_.SetIdle(Report_.TargetId, std::string(), 0);
	}
	else if (Report_.Kind == Report::What::Event ? !Store_.DeleteEvent(Report_.TargetId) : Report_.Kind == Report::What::Offer ? !Store_.DeleteOffer(Report_.TargetId) : !Store_.DeleteMessage(Report_.TargetId))
	{
		Say(T("Unable to delete it."), true);
		return;
	}
	Store_.CloseReport(Report_.Id);
	Log(std::string(bLook ? "cleared the idle screen of " : Report_.Kind == Report::What::Event ? "deleted an event by " : Report_.Kind == Report::What::Offer ? "deleted an offer by " : "deleted a post by ") + About + ": " + Report_.Subject);
	BackToReports();
	Say(bLook ? T("Cleared.") : T("Deleted."));
}

void Session::KeyPlayers(char32_t K)
{
	if (MoveSelection(K, static_cast<int>(Players_.size())))
	{
		return;
	}
	if (K == key::Escape || Lower(K) == U'q')
	{
		Selected_ = 1;
		Open(View::Staff);
	}
	else if (Lower(K) == U'f')
	{
		NameText_.clear();
		View_ = View::FindPlayer;
	}
	else if (K == key::Enter && !Players_.empty())
	{
		OpenPlayer(Players_[static_cast<size_t>(Selected_)].Who.Id, View::Players);
	}
}

void Session::OpenPlayer(int64_t Id, View Back)
{
	const auto Found = Store_.Players("#" + std::to_string(Id));
	if (Found.empty())
	{
		Say(T("That player has been deleted."), true);
		return;
	}
	Player_ = Found.front();
	PlayerBack_ = Back;
	Open(View::OnePlayer);
}

std::vector<Session::Action> Session::Actions()
{
	using What = Action::What;
	static constexpr struct { const char* Text; int64_t Seconds; } Times[] = {{"for an hour", 3600}, {"for a day", 86400}, {"for a week", 604800}, {"for good", -1}};
	const Standing& State = Player_.State;
	std::vector<Action> Out;
	for (const bool bBan : {false, true})
	{
		const What Kind = bBan ? What::Ban : What::Mute;
		if ((bBan ? State.BannedUntil : State.MutedUntil) != 0)
		{
			Out.push_back({Kind, bBan ? T("Lift the ban") : T("Lift the mute"), 0});
			continue;
		}
		for (const auto& Time : Times)
		{
			Out.push_back({Kind, T((bBan ? "Ban " : "Mute ") + std::string(Time.Text)), Time.Seconds});
		}
	}
	Out.push_back({What::DeletePosts, T("Delete all they posted"), 0});
	if (Level() >= level::Sysop)
	{
		static constexpr const char* Names[] = {"Make an ordinary player", "Make a moderator", "Make a sysop"};
		for (int i = level::Player; i <= level::Sysop; ++i)
		{
			if (i != State.Level)
			{
				Out.push_back({What::Level, T(Names[i]), i});
			}
		}
	}
	return Out;
}

void Session::KeyOnePlayer(char32_t K)
{
	const std::vector<Action> Items = Actions();
	if (MoveSelection(K, static_cast<int>(Items.size())))
	{
		return;
	}
	if (K == key::Escape || Lower(K) == U'q')
	{
		Selected_ = 0;
		Open(PlayerBack_);
		for (size_t i = 0; View_ == View::Players && i < Players_.size(); ++i)
		{
			if (Players_[i].Who.Id == Player_.Who.Id)
			{
				Selected_ = static_cast<int>(i);
			}
		}
		return;
	}
	if (K != key::Enter)
	{
		return;
	}
	const Action Item = Items[static_cast<size_t>(std::min(Selected_, static_cast<int>(Items.size()) - 1))];
	if (const std::string Refusal = StaffRefusal(Player_.Who.Id); !Refusal.empty())
	{
		Say(Refusal, true);
		return;
	}
	if (Item.Kind == Action::What::Level && (Level() < level::Sysop || Item.Value < Player_.State.FixedLevel))
	{
		Say(T("That is set in the server's settings."), true);
		return;
	}
	if (!ActionArmed_)
	{
		ActionArmed_ = true;
		Say(F("Press Enter again: {0}.", {Item.Text}));
		return;
	}
	const int64_t Id = Player_.Who.Id;
	std::string Done = T("Done.");
	bool bOk = true;
	switch (Item.Kind)
	{
	case Action::What::Mute: bOk = Store_.SetMuted(Id, Item.Value); break;
	case Action::What::Ban: bOk = Store_.SetBanned(Id, Item.Value); break;
	case Action::What::Level: bOk = Store_.SetLevel(Id, static_cast<int>(Item.Value)); break;
	case Action::What::DeletePosts: Done = F("Deleted {0} posts.", {std::to_string(Store_.DeletePostsOf(Id))}); break;
	}
	if (bOk)
	{
		Log(NameOf(Id, Player_.Who.Name) + ": " + Item.Text);
	}
	OpenPlayer(Id, PlayerBack_);
	// On what undoes it, rather than on whatever is in its place now.
	const std::vector<Action> Now = Actions();
	for (size_t i = 0; i < Now.size(); ++i)
	{
		if (Now[i].Kind == Item.Kind && Now[i].Value == 0 && Item.Kind != Action::What::Level)
		{
			Selected_ = static_cast<int>(i);
		}
	}
	Say(bOk ? Done : T("Unable to do that."), !bOk);
}

void Session::KeyLog(char32_t K)
{
	if (MoveSelection(K, static_cast<int>(Log_.size())))
	{
		return;
	}
	if (K == key::Escape || Lower(K) == U'q')
	{
		Selected_ = 2;
		Open(View::Staff);
	}
}

void Session::KeyServerBoards(char32_t K)
{
	if (MoveSelection(K, 1 + static_cast<int>(ServerBoards_.size())))
	{
		return;
	}
	if (K == key::Escape || Lower(K) == U'q')
	{
		Selected_ = 3;
		Open(View::Staff);
		return;
	}
	if (Selected_ == 0)
	{
		if (K != key::Enter)
		{
			return;
		}
		if (ServerBoards_.size() >= 50)
		{
			Say(T("There are as many boards as there can be."), true);
			return;
		}
		RenameId_ = 0;
		NameText_.clear();
		View_ = View::ServerBoard;
		return;
	}
	const Board B = ServerBoards_[static_cast<size_t>(Selected_ - 1)];
	switch (Lower(K))
	{
	case key::Enter:
	case U'n':
		RenameId_ = B.Id;
		NameText_ = Decode(B.Name);
		View_ = View::ServerBoard;
		break;
	case U's':
		Store_.UpdateBoard(B.Id, !B.Shared, B.ReadOnly);
		Log((B.Shared ? "stopped sharing the board " : "shared the board ") + B.Name);
		Open(View::ServerBoards);
		Say(B.Shared ? T("Groups can no longer carry it.") : T("Groups can carry it on theirs now."));
		break;
	case U'r':
		Store_.UpdateBoard(B.Id, B.Shared, !B.ReadOnly);
		Log((B.ReadOnly ? "let everyone post on the board " : "made read-only the board ") + B.Name);
		Open(View::ServerBoards);
		break;
	case U'd':
		if (!DeleteArmed_)
		{
			DeleteArmed_ = true;
			Say(T("Press D again to delete it and its messages for good."));
			return;
		}
		if (!Store_.DeleteBoard(B.Id))
		{
			Say(T("Unable to delete it."), true);
			return;
		}
		Log("deleted the board " + B.Name);
		Open(View::ServerBoards);
		Say(T("Deleted."));
		break;
	default: break;
	}
}

void Session::DrawStaff()
{
	const bool bSysop = Level() >= level::Sysop;
	Screen_.Put(1, 1, bSysop ? T("Sysop menu") : T("Moderate"), kLabel);
	DrawRow(FirstRow(), Selected_ == 0, T("Reports"), F("{0} to settle", {std::to_string(Store_.ReportCount())}), kNormal);
	DrawRow(FirstRow() + 1, Selected_ == 1, T("Players"), bSysop ? T("mute, ban, choose staff") : T("mute and ban"), kNormal);
	DrawRow(FirstRow() + 2, Selected_ == 2, T("What staff have done"), "", kNormal);
	if (bSysop)
	{
		DrawRow(FirstRow() + 3, Selected_ == 3, T("The server's boards"), T("add and change"), kNormal);
		DrawRow(FirstRow() + 4, Selected_ == 4, T("The groups' boards"), T("give, close, reopen"), kNormal);
		DrawRow(FirstRow() + 5, Selected_ == 5, T("Back up now"), F("last: {0}", {Host_.LastBackup()}), kNormal);
	}
	Help_ = T("Enter:Open  Q:Back");
}

void Session::DrawReports()
{
	static constexpr const char* Kinds[] = {"Post", "Mail", "Look", "Offer", "Event"};
	Screen_.Put(1, 1, T("Reports"), kLabel);
	const int Count = static_cast<int>(Reports_.size());
	if (Count == 0)
	{
		Screen_.Put(2, FirstRow() + 1, T("There is nothing to settle."), kNormal);
	}
	const int Top = ListTop(Selected_, Count);
	for (int i = Top; i < Count && i < Top + ListRows(); ++i)
	{
		const Report& Item = Reports_[static_cast<size_t>(i)];
		DrawRow(FirstRow() + i - Top, i == Selected_, T(Kinds[static_cast<int>(Item.Kind)]) + " " + (Item.Author.empty() ? Item.Place : Item.Author),
				(Item.Reporters > 1 ? std::to_string(Item.Reporters) + "x " : "") + Item.Subject, kBright);
	}
	Help_ = Count > 0 ? T("Enter:Read  Q:Back") : T("Q:Back");
}

void Session::DrawOneReport()
{
	const bool bLook = Report_.Kind == Report::What::Look;
	const std::string Author = Report_.AuthorId != 0 ? NameAndNumber(Report_.Author, Report_.AuthorId) : T("somebody");
	Screen_.Put(1, 1, bLook ? F("Board {0}, by {1}", {Report_.Place, Author}) : F("{0} in {1}", {Author, Report_.Place}), kLabel);
	Screen_.Put(1, 2, Report_.Subject, kBright);
	// Not who it was, to a moderator who is the one reported.
	const std::string Others = Report_.Reporters > 1 ? F(" and {0} more", {std::to_string(Report_.Reporters - 1)}) : "";
	Screen_.Put(1, 3, CanSettle(Report_) ? F("Reported by {0}{1}", {NameAndNumber(Report_.Reporter.Name, Report_.Reporter.Id), Others}) : F("Reported by {0}", {std::to_string(Report_.Reporters)}), kDim);
	DrawMessage(Decode(Report_.Body));
	const bool bWide = Screen_.Columns() >= 60;
	const std::string Act = bLook ? (bWide ? T("D:Clear screen  N:Take away name  ") : T("D:Clear N:Name ")) : Report_.Kind != Report::What::Mail ? (bWide ? T("D:Delete  ") : T("D:Del ")) : "";
	Help_ = Act + (bWide ? T("L:Leave it  P:The player  Q:Back") : T("L:Leave P:Player Q"));
}

std::string Session::DescribeStanding(const Standing& State) const
{
	std::string Out = State.Level >= level::Sysop ? T("sysop") : State.Level == level::Moderator ? T("moderator") : "";
	const auto Add = [&Out](const std::string& Text) { Out += (Out.empty() ? "" : ", ") + Text; };
	if (State.BannedUntil != 0)
	{
		Add(T("banned"));
	}
	if (State.MutedUntil != 0)
	{
		Add(T("muted"));
	}
	return Out;
}

void Session::DrawPlayers()
{
	Screen_.Put(1, 1, PlayerFilter_.empty() ? T("Players, the last to log on first") : F("Players: {0}", {PlayerFilter_}), kLabel);
	const int Count = static_cast<int>(Players_.size());
	if (Count == 0)
	{
		Screen_.Put(2, FirstRow() + 1, T("Nobody."), kNormal);
	}
	const int Top = ListTop(Selected_, Count);
	for (int i = Top; i < Count && i < Top + ListRows(); ++i)
	{
		const PlayerInfo& Item = Players_[static_cast<size_t>(i)];
		DrawRow(FirstRow() + i - Top, i == Selected_, NameAndNumber(Item.Who.Name, Item.Who.Id), DescribeStanding(Item.State), kBright);
	}
	Help_ = T("Enter:Open  F:Find  Q:Back");
}

void Session::DrawOnePlayer()
{
	const Standing& State = Player_.State;
	const std::string Text = DescribeStanding(State);
	Screen_.Put(1, 1, NameAndNumber(Player_.Who.Name, Player_.Who.Id) + (Text.empty() ? "" : ", " + Text), kLabel);
	Screen_.Put(1, 2, State.BannedUntil != 0 ? F("Banned {0}", {Until(State.BannedUntil)}) : State.MutedUntil != 0 ? F("Muted {0}", {Until(State.MutedUntil)}) : F("Last on {0}", {When(Player_.LastSeen)}), kDim);
	const std::vector<Action> Items = Actions();
	const int Count = static_cast<int>(Items.size());
	const int Rows = ListRows() - 2;
	const int Top = std::clamp(Selected_ - Rows / 2, 0, std::max(0, Count - Rows));
	for (int i = Top; i < Count && i < Top + Rows; ++i)
	{
		DrawRow(4 + i - Top, i == Selected_, Items[static_cast<size_t>(i)].Text, "", kNormal);
	}
	Help_ = T("Enter:Do it  Q:Back");
}

void Session::DrawLog()
{
	Screen_.Put(1, 1, T("What staff have done"), kLabel);
	const int Count = static_cast<int>(Log_.size());
	const int Top = ListTop(Selected_, Count);
	const bool bWide = Screen_.Columns() >= 60;
	for (int i = Top; i < Count && i < Top + ListRows(); ++i)
	{
		const LogLine& Item = Log_[static_cast<size_t>(i)];
		const int Y = FirstRow() + i - Top;
		const bool bSelected = i == Selected_;
		if (bSelected)
		{
			Screen_.Fill(Y, kSelected);
		}
		int X = bWide ? Screen_.Put(1, Y, When(Item.At) + "  ", bSelected ? kSelected : kDim) : 1;
		X = Screen_.Put(X, Y, Item.Who + " ", bSelected ? kSelected : kLabel);
		Screen_.Put(X, Y, Item.What, bSelected ? kSelected : kNormal);
	}
	Help_ = T("Q:Back");
}

void Session::DrawServerBoards()
{
	Screen_.Put(1, 1, T("The server's boards"), kLabel);
	const int Count = 1 + static_cast<int>(ServerBoards_.size());
	const int Top = ListTop(Selected_, Count);
	for (int i = Top; i < Count && i < Top + ListRows(); ++i)
	{
		const int Y = FirstRow() + i - Top;
		if (i == 0)
		{
			DrawRow(Y, Selected_ == 0, T("Add a board"), "", kNormal);
			continue;
		}
		const Board& B = ServerBoards_[static_cast<size_t>(i - 1)];
		DrawRow(Y, i == Selected_, B.Name, std::string(B.Shared ? T("shared") : T("not shared")) + (B.ReadOnly ? T(", staff post") : ""), kBright);
	}
	Help_ = Selected_ == 0 ? T("Enter:Add  Q:Back") : T("N:Name S:Share R:Read-only D:Delete Q");
}

// ------------------------------------------------------------------------- Moving and closing a group's system

std::optional<User> Session::PickPlayer(const std::string& Text)
{
	const std::vector<User> Found = Store_.FindUsers(Text);
	if (Found.size() == 1)
	{
		return Found.front();
	}
	if (Found.empty())
	{
		Say(T("No player by that name has used the board."), true);
		return std::nullopt;
	}
	std::string Numbers;
	for (size_t i = 0; i < Found.size() && i < 6; ++i)
	{
		Numbers += " #" + std::to_string(Found[i].Id);
	}
	Say(F("More than one. Type a number:{0}", {Numbers}), true);
	return std::nullopt;
}

std::string Session::SizeOf(const GroupBoard& B) const
{
	return std::to_string(B.Boards) + (B.Boards == 1 ? T(" board, ") : T(" boards, ")) + std::to_string(B.Messages) + (B.Messages == 1 ? T(" message") : T(" messages"));
}

std::vector<Session::MoveItem> Session::Moves(bool Counts)
{
	using What = MoveItem::What;
	std::vector<MoveItem> Own;
	std::vector<MoveItem> Others;
	const Group& Mine = Host_.UserGroup;
	if (!Host_.GroupSystems || Mine.Key.empty())
	{
		return Own;
	}
	for (const GroupBoard& B : Store_.GroupBoards(Counts))
	{
		const bool bOpen = B.ClosedAt == 0;
		const bool bOwn = B.Info.GroupKey == Mine.Key;
		if (bOwn && Mine.Leader)
		{
			if (!bOpen)
			{
				Others.push_back({What::Reopen, B});
				continue;
			}
			Own.push_back({B.OfferedTo.empty() ? What::Offer : What::TakeBack, B});
			Own.push_back({What::Close, B});
		}
		else if (bOpen && !bOwn && B.OfferedTo == Mine.Key)
		{
			if (Mine.Leader)
			{
				Others.push_back({What::TakeOver, B});
			}
		}
		// The group was merged into this one, or broke up. Whoever led it last can bring its board along.
		else if (bOpen && !bOwn && B.Leader.Id == User_.Id && !Host_.GroupExists(B.Info.GroupKey))
		{
			Others.push_back({What::Bring, B});
		}
	}
	Own.insert(Own.end(), Others.begin(), Others.end());
	return Own;
}

std::string Session::FitRefusal(int64_t SystemId, const std::string& GroupKey)
{
	int Boards = 0;
	bool bHasOne = false;
	for (const GroupBoard& B : Store_.GroupBoards())
	{
		const bool bTarget = B.ClosedAt == 0 && B.Info.GroupKey == GroupKey;
		if (bTarget && B.Info.Id == SystemId)
		{
			return T("It is theirs already.");
		}
		bHasOne |= bTarget;
		Boards += bTarget || B.Info.Id == SystemId ? B.Boards : 0;
	}
	return bHasOne && Boards > Host_.MaxGroupBoards ? T("Too many boards for one group. Delete some first.") : std::string();
}

bool Session::IsCurrent(const MoveItem& Item)
{
	const std::vector<MoveItem> Now = Moves(false);
	return std::any_of(Now.begin(), Now.end(), [&Item](const MoveItem& M) { return M.Kind == Item.Kind && M.Board.Info.Id == Item.Board.Info.Id; });
}

void Session::DoMove(const MoveItem& Item)
{
	using What = MoveItem::What;
	const int64_t Id = Item.Board.Info.Id;
	if (!IsCurrent(Item))
	{
		Open(View_);
		Say(T("That has changed. Look again."), true);
		return;
	}
	const std::string Key = Host_.UserGroup.Key;
	const auto Own = Store_.SystemOfGroup(Key);
	const bool bTake = Item.Kind == What::TakeOver || Item.Kind == What::Reopen;
	if (Item.Kind == What::Offer)
	{
		GiveId_ = 0;
		NameText_.clear();
		View_ = View::OfferTo;
		return;
	}
	if (Item.Kind == What::TakeBack)
	{
		const bool bOk = Store_.OfferSystem(Id, std::string(), 0);
		Open(View_);
		Say(bOk ? T("The offer is taken back.") : T("Unable to do that."), !bOk);
		return;
	}
	if (const std::string Refusal = bTake ? FitRefusal(Id, Key) : std::string(); !Refusal.empty())
	{
		Say(Refusal, true);
		return;
	}
	if (!ActionArmed_)
	{
		ActionArmed_ = true;
		// Together, the rules of the one that stays are for all of it. That can't be undone, so it is said first.
		Say(Item.Kind == What::Close ? T("Press Enter again to close it to all.") : Item.Kind == What::Bring ? T("Press Enter again. Your leader decides.")
			: !Own ? T("Press Enter again to make it yours.") : Own->Access == Visitors::None ? T("Press Enter again to join it to yours.") : T("Enter again. Your visitors can read it."));
		return;
	}
	const bool bOk = Item.Kind == What::Close ? Store_.CloseSystem(Id) : Item.Kind == What::Bring ? Store_.OfferSystem(Id, Key, User_.Id) : Store_.MoveSystem(Id, Key);
	Selected_ = 0;
	Open(View::Manage);
	Say(!bOk ? T("Unable to do that.") : Item.Kind == What::Close ? F("Closed. You can reopen it for {0} days.", {std::to_string(kReopenDays)})
		: Item.Kind == What::Bring ? T("Your leader can take it over now.") : Own ? T("Its boards are on yours now.") : Item.Kind == What::Reopen ? T("It is open again.") : T("It is yours now."), !bOk);
}

void Session::Decline(const MoveItem& Item)
{
	if (Item.Kind != MoveItem::What::TakeOver)
	{
		return;
	}
	if (!IsCurrent(Item))
	{
		Open(View_);
		Say(T("That has changed. Look again."), true);
		return;
	}
	Store_.OfferSystem(Item.Board.Info.Id, std::string(), 0);
	Open(View_);
	Say(T("Declined."));
}

void Session::KeyMove(char32_t K)
{
	if (MoveSelection(K, static_cast<int>(Moves_.size())))
	{
		return;
	}
	if (K == key::Escape || Lower(K) == U'q')
	{
		Selected_ = 6;
		Open(View::Manage);
	}
	else if (!Moves_.empty() && (K == key::Enter || Lower(K) == U'd'))
	{
		const MoveItem Item = Moves_[static_cast<size_t>(Selected_)];
		K == key::Enter ? DoMove(Item) : Decline(Item);
	}
}

void Session::OfferToEntered(const std::string& Text)
{
	const auto Player = Text.empty() ? std::nullopt : PickPlayer(Text);
	if (!Player)
	{
		return;
	}
	const Group To = Store_.GroupOf(Player->Id);
	const std::string Who = NameOf(Player->Id, Player->Name);
	if (To.Key.empty() || (GiveId_ == 0 && !To.Leader))
	{
		Say(GiveId_ == 0 ? F("{0} doesn't lead a group.", {Who}) : F("{0} isn't in a group.", {Who}), true);
		return;
	}
	if (GiveId_ == 0)
	{
		const auto Own = Host_.UserGroup.Leader ? Store_.SystemOfGroup(Host_.UserGroup.Key) : std::nullopt;
		if (!Own || To.Key == Host_.UserGroup.Key)
		{
			Say(Own ? T("That is your own group.") : T("Only the leader can do that."), true);
			return;
		}
		const bool bOk = Store_.OfferSystem(Own->Id, To.Key, Player->Id);
		Selected_ = 0;
		Open(View::Move);
		Say(bOk ? T("Offered. It is yours until they accept.") : T("Unable to do that."), !bOk);
		return;
	}
	if (const std::string Refusal = FitRefusal(GiveId_, To.Key); !Refusal.empty())
	{
		Say(Refusal, true);
		return;
	}
	if (!ActionArmed_)
	{
		ActionArmed_ = true;
		Say(F("Enter again: to {0}'s group.", {Who}));
		return;
	}
	const bool bOk = Store_.MoveSystem(GiveId_, To.Key);
	if (bOk)
	{
		Log("gave board @" + std::to_string(GiveId_) + " to the group of " + Who);
	}
	Open(View::GroupBoards);
	Say(bOk ? T("Given.") : T("Unable to do that."), !bOk);
}

void Session::KeyGroupBoards(char32_t K)
{
	if (MoveSelection(K, static_cast<int>(GroupBoards_.size())))
	{
		return;
	}
	if (K == key::Escape || Lower(K) == U'q')
	{
		Selected_ = 4;
		Open(View::Staff);
		return;
	}
	const char32_t C = Lower(K);
	if (GroupBoards_.empty() || (C != U'g' && C != U'c'))
	{
		return;
	}
	const GroupBoard B = GroupBoards_[static_cast<size_t>(Selected_)];
	const int64_t Id = B.Info.Id;
	// As things are now, not when the list was made.
	const std::vector<GroupBoard> Now = Store_.GroupBoards(false);
	if (std::none_of(Now.begin(), Now.end(), [&B, Id](const GroupBoard& G) { return G.Info.Id == Id && (G.ClosedAt != 0) == (B.ClosedAt != 0) && G.Info.GroupKey == B.Info.GroupKey; }))
	{
		Open(View::GroupBoards);
		Say(T("That has changed. Look again."), true);
		return;
	}
	if (C == U'g')
	{
		GiveId_ = Id;
		NameText_.clear();
		View_ = View::OfferTo;
		return;
	}
	const bool bReopen = B.ClosedAt != 0;
	if (const std::string Refusal = bReopen ? FitRefusal(Id, B.Info.GroupKey) : std::string(); !Refusal.empty())
	{
		Say(Refusal, true);
		return;
	}
	if (!ActionArmed_)
	{
		ActionArmed_ = true;
		Say(bReopen ? T("Press C again to reopen it.") : T("Press C again to close it to all."));
		return;
	}
	const bool bOk = bReopen ? Store_.MoveSystem(Id, B.Info.GroupKey) : Store_.CloseSystem(Id);
	if (bOk)
	{
		Log((bReopen ? "reopened the board " : "closed the board ") + B.Info.Name + " @" + std::to_string(Id));
	}
	Open(View::GroupBoards);
	Say(!bOk ? T("Unable to do that.") : bReopen ? T("Open again.") : F("Closed. It is kept for {0} days.", {std::to_string(kReopenDays)}), !bOk);
}

void Session::DrawMoves(int Y, int FirstRowIndex)
{
	static constexpr const char* Names[] = {"Offer it to a leader", "Take back the offer", "Close it", "Take over", "Reopen", "Bring along"};
	for (size_t i = 0; i < Moves_.size() && Y < Screen_.Rows() - 2; ++i, ++Y)
	{
		using What = MoveItem::What;
		const MoveItem& Item = Moves_[i];
		const bool bSelected = Selected_ == FirstRowIndex + static_cast<int>(i);
		const std::string Text = Item.Kind == What::TakeBack && Item.Board.OfferedPlayer.Id != 0 ? F("to {0}", {NameAndNumber(Item.Board.OfferedPlayer.Name, Item.Board.OfferedPlayer.Id)})
			: Item.Kind == What::Offer || Item.Kind == What::Close ? SizeOf(Item.Board) : Item.Board.Info.Name + ", " + SizeOf(Item.Board);
		DrawRow(Y, bSelected, T(Names[static_cast<int>(Item.Kind)]), Text, kBright);
		if (bSelected)
		{
			Help_ = Item.Kind == What::TakeOver ? T("Enter:Take it  D:Decline  Q:Back") : T("Enter:Do it  Q:Back");
		}
	}
}

void Session::DrawMove()
{
	Screen_.Put(1, 1, F("Move or close the {0} board", {Host_.UserGroup.Name}), kLabel);
	Help_ = T("Q:Back");
	DrawMoves(FirstRow(), 0);
}

void Session::DrawGroupBoards()
{
	Screen_.Put(1, 1, T("The groups' boards"), kLabel);
	const int Count = static_cast<int>(GroupBoards_.size());
	if (Count == 0)
	{
		Screen_.Put(2, FirstRow() + 1, T("No group has one yet."), kNormal);
	}
	const int Top = ListTop(Selected_, Count);
	for (int i = Top; i < Count && i < Top + ListRows(); ++i)
	{
		const GroupBoard& B = GroupBoards_[static_cast<size_t>(i)];
		const std::string Leader = B.Leader.Id != 0 ? NameAndNumber(B.Leader.Name, B.Leader.Id) + (Screen_.Columns() >= 60 ? F(", last on {0}", {When(B.LeaderSeen)}) : "") : "";
		DrawRow(FirstRow() + i - Top, i == Selected_, "@" + std::to_string(B.Info.Id) + " " + B.Info.Name, (B.ClosedAt != 0 ? T("closed  ") : "") + Leader, B.ClosedAt != 0 ? kDim : kBright);
	}
	Help_ = Count == 0 ? T("Q:Back") : GroupBoards_[static_cast<size_t>(Selected_)].ClosedAt != 0 ? T("C:Reopen  G:Give to a group  Q:Back") : T("C:Close  G:Give to a group  Q:Back");
}

} // namespace bbs
