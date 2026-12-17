// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#include "Misc/ConfigCacheIni.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "BbsBackup.h"
#include "BbsIdentity.h"
#include "BbsSettings.h"
#include "BbsLanguages.h"
#include "BbsStore.h"
#include "Core/BbsText.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "SBbsScreen.h"

#include <algorithm>

static constexpr EAutomationTestFlags Flags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter;

namespace
{
	/** A new database in the Saved folder, deleted afterwards. */
	struct FTestBoard
	{
		FString Path = FPaths::CreateTempFilename(*(FPaths::ProjectSavedDir() / TEXT("HeyoteBBS")), TEXT("test"), TEXT(".sqlite"));
		TArray<FBbsBoardSettings> Boards;
		FBbsStore Store;
		FString Error;

		FTestBoard()
		{
			Boards.SetNum(2);
			Boards[0].Tag = Boards[0].Name = TEXT("General");
			Boards[1].Tag = Boards[1].Name = TEXT("News");
			Boards[1].bReadOnly = true;
		}
		~FTestBoard()
		{
			Store.Close();
			IFileManager::Get().Delete(*Path);
		}
		bool Open(int32 MaxMessages = 500, int32 MaxMail = 200) { return Open(FBbsLimits{MaxMessages, MaxMail}); }
		bool Open(const FBbsLimits& Limits) { return Store.Open(Path, TEXT("Test"), Boards, Limits, Error); }
	};

	bbs::Host MakeHost()
	{
		bbs::Host Host;
		Host.SystemName = "Test";
		Host.Online = [] { return std::vector<bbs::User>(); };
		Host.Filter = [](const std::string& Text) { return Text; };
		Host.FormatTime = [](int64_t) { return std::string("now"); };
		Host.WriteRefusal = [] { return std::string(); };
		Host.Written = [](int64_t, int64_t) {};
		Host.Reported = [] {};
		Host.GroupExists = [](const std::string&) { return true; };
		Host.Backup = [] { return true; };
		Host.LastBackup = [] { return std::string("never"); };
		return Host;
	}

	void Type(bbs::Session& S, const char* Text)
	{
		for (; *Text; ++Text)
		{
			S.Key(*Text == '\n' ? bbs::key::Enter : static_cast<char32_t>(*Text));
		}
	}

	bool Shows(const bbs::Session& S, const char* Text)
	{
		return S.GetScreen().Text().find(Text) != std::string::npos;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBbsIdentityTest, "HeyoteBBS.Identity", Flags)
bool FBbsIdentityTest::RunTest(const FString&)
{
	UBbsSettings* Settings = NewObject<UBbsSettings>();
	BbsIdentity::FClaims Steam;
	Steam.OnlineIdType = TEXT("STEAM");
	Steam.OnlineId = TEXT("76561190000000001");
	Steam.CharacterName = TEXT("Alex");
	BbsIdentity::FClaims NoSteam;
	NoSteam.CharacterName = TEXT("Alex");
	FString Error;

	Settings->PlayerId = EBbsPlayerId::SteamId;
	TestEqual("Steam ID", BbsIdentity::Resolve(*Settings, Steam, Error), FString(TEXT("steam:76561190000000001")));
	Settings->PlayerId = EBbsPlayerId::SteamIdAndCharacter;
	TestEqual("Steam ID and character", BbsIdentity::Resolve(*Settings, Steam, Error), FString(TEXT("steam:76561190000000001|char:alex")));
	Settings->PlayerId = EBbsPlayerId::CharacterName;
	TestEqual("Character", BbsIdentity::Resolve(*Settings, Steam, Error), FString(TEXT("char:alex")));

	Settings->PlayerId = EBbsPlayerId::SteamId;
	Settings->WithoutSteam = EBbsWithoutSteam::Refuse;
	TestEqual("Refused without Steam", BbsIdentity::Resolve(*Settings, NoSteam, Error), FString());
	TestFalse("Says why", Error.IsEmpty());
	// Another kind of ID must not pass as a Steam ID.
	Steam.OnlineIdType = TEXT("NULL");
	TestEqual("Other ID refused", BbsIdentity::Resolve(*Settings, Steam, Error), FString());

	Settings->WithoutSteam = EBbsWithoutSteam::PlayerKey;
	TestEqual("No key yet", BbsIdentity::Resolve(*Settings, NoSteam, Error), FString());
	NoSteam.Proof = BbsIdentity::MakeProofFromKey(TEXT("key one"), TEXT("board one"));
	const FString One = BbsIdentity::Resolve(*Settings, NoSteam, Error);
	TestTrue("Key accepted", One.StartsWith(TEXT("key:")));
	TestFalse("The proof itself isn't stored", One.Contains(NoSteam.Proof, ESearchCase::IgnoreCase));
	TestEqual("The same key is the same player", BbsIdentity::Resolve(*Settings, NoSteam, Error), One);
	NoSteam.Proof = BbsIdentity::MakeProofFromKey(TEXT("key two"), TEXT("board one"));
	TestNotEqual("The same name with another key is another player", BbsIdentity::Resolve(*Settings, NoSteam, Error), One);
	NoSteam.Proof = BbsIdentity::MakeProofFromKey(TEXT("key one"), TEXT("board two"));
	TestNotEqual("Another board gets another proof", BbsIdentity::Resolve(*Settings, NoSteam, Error), One);

	TestEqual("Names can't look like numbers", BbsIdentity::CleanName(TEXT("  Al#12\tex\x202E ")), FString(TEXT("Al12ex")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBbsStoreTest, "HeyoteBBS.Store", Flags)
bool FBbsStoreTest::RunTest(const FString&)
{
	FTestBoard T;
	if (!TestTrue("Opens", T.Open(3, 2)))
	{
		AddError(T.Error);
		return false;
	}
	const int64 Alex = T.Store.Login(TEXT("a"), TEXT("Alex"));
	const int64 Blake = T.Store.Login(TEXT("b"), TEXT("Blake"));
	TestEqual("Logging in again is the same player", T.Store.Login(TEXT("a"), TEXT("Alexis")), Alex);
	TestEqual("Numbers don't skip", T.Store.Login(TEXT("c"), TEXT("Casey")), Blake + 1);
	TestEqual("Found by new name", static_cast<int32>(T.Store.FindUsers("ALEXIS").size()), 1);
	TestEqual("Found by number", static_cast<int32>(T.Store.FindUsers("#" + std::to_string(Blake)).size()), 1);

	const int64 General = T.Store.Boards(Alex)[0].Id;
	for (int32 i = 0; i < 5; ++i)
	{
		TestTrue("Posts", T.Store.Post(Alex, General, "It's \"quoted\"; DROP TABLE messages", "Caf\xC3\xA9 " + std::to_string(i)));
	}
	auto Messages = T.Store.Messages(Blake, General);
	TestEqual("Old posts are deleted", static_cast<int32>(Messages.size()), 3);
	TestEqual("Unread", T.Store.Boards(Blake)[0].Unread, 3);
	TestEqual("Your own aren't new to you", T.Store.Boards(Alex)[0].Unread, 0);
	TestTrue("Text is kept", T.Store.Read(Blake, Messages[0].Id)->Body == "Caf\xC3\xA9 4");
	TestEqual("Reading marks it", T.Store.Boards(Blake)[0].Unread, 2);

	TestTrue("Mail", T.Store.SendMail(Alex, Blake, "Hi", "Secret"));
	const int64 MailId = T.Store.Mail(Blake)[0].Id;
	TestFalse("Others can't read mail", T.Store.ReadMail(Alex, MailId).has_value());
	T.Store.DeleteMail(Alex, MailId);
	TestTrue("Or delete it", T.Store.ReadMail(Blake, MailId).has_value());

	T.Store.SetBlocked(Blake, Alex, true);
	TestFalse("Blocked mail is refused", T.Store.SendMail(Alex, Blake, "Hi", "Again"));
	TestEqual("Blocked posts are hidden", static_cast<int32>(T.Store.Messages(Blake, General).size()), 0);
	T.Store.SetBlocked(Blake, Alex, false);

	const FString BoardId = T.Store.GetBoardId();
	T.Store.Close();
	T.Boards.SetNum(1);
	TestTrue("Opens again", T.Open(3, 2));
	TestEqual("The same board", T.Store.GetBoardId(), BoardId);
	TestEqual("Messages are still there", static_cast<int32>(T.Store.Messages(Blake, General).size()), 3);
	TestEqual("A board taken out of the settings is hidden", static_cast<int32>(T.Store.Boards(Blake).size()), 1);

	const int64 Own = T.Store.CreateSystem("a", "Alexis's");
	T.Store.SetIdle(Own, "By Alexis", Alex);
	T.Store.OfferSystem(Own, "x", Alex);
	TestTrue("Forgets", T.Store.ForgetPlayer(Alex));
	TestTrue("What they wrote on the terminals too", T.Store.GetSystem(Own)->Idle.empty() && T.Store.GetSystem(Own)->IdleBy == 0 && T.Store.GroupBoards()[0].OfferedPlayer.Id == 0);
	TestEqual("Their posts are gone", static_cast<int32>(T.Store.Messages(Blake, General).size()), 0);
	TestEqual("And their mail", static_cast<int32>(T.Store.Mail(Blake).size()), 0);
	TestFalse("Only once", T.Store.ForgetPlayer(Alex));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBbsSessionTest, "HeyoteBBS.Session", Flags)
bool FBbsSessionTest::RunTest(const FString&)
{
	FTestBoard T;
	if (!TestTrue("Opens", T.Open()))
	{
		return false;
	}
	const bbs::User Alex{T.Store.Login(TEXT("a"), TEXT("Alex")), "Alex"};
	const bbs::User Blake{T.Store.Login(TEXT("b"), TEXT("Blake")), "Blake"};

	bbs::Session A(T.Store, MakeHost(), Alex, bbs::Device{"Terminal"});
	TestTrue("Main menu", Shows(A, "Private mail"));
	Type(A, "b\npHello\nFirst line\nSecond lime");
	A.Key(bbs::key::Back);
	A.Key(bbs::key::Back);
	Type(A, "ne");
	TestTrue("Editor", Shows(A, "Second line"));
	A.Key(bbs::key::Send);
	TestTrue("Posted", Shows(A, "Posted.") && Shows(A, "Hello"));
	Type(A, "qqmwblake\nPrivate\nJust for you");
	A.Key(bbs::key::Send);
	TestTrue("Sent", Shows(A, "Sent to Blake"));

	// A tablet's narrow screen, and only one board.
	bbs::Device Tablet{"Tablet", 40, 16, {"General"}, true};
	bbs::Session B(T.Store, MakeHost(), Blake, Tablet);
	TestTrue("New", Shows(B, "1 new"));
	Type(B, "b");
	TestFalse("Other boards are left out", Shows(B, "News"));
	Type(B, "\nn");
	TestTrue("Reads", Shows(B, "Second line") && Shows(B, "Alex #"));
	Type(B, "d");
	TestTrue("Can't delete another's", Shows(B, "your own messages"));
	Type(B, "qqqm\n");
	TestTrue("Reads mail", Shows(B, "Just for you"));
	Type(B, "rThanks");
	B.Key(bbs::key::Send);
	TestEqual("The reply arrives", T.Store.UnreadMail(Alex.Id), 1);
	Type(B, "dx");
	Type(B, "\nd");
	TestTrue("Asks first", Shows(B, "Press D again"));
	Type(B, "d");
	TestEqual("Deletes", static_cast<int32>(T.Store.Mail(Blake.Id).size()), 0);

	// The read-only board.
	bbs::Session C(T.Store, MakeHost(), Blake, bbs::Device{"Terminal"});
	C.Key(U'b');
	C.Key(bbs::key::Down);
	Type(C, "\np");
	TestTrue("Read-only", Shows(C, "Only moderators"));

	// No key, in any order, may crash it.
	const auto MakeLeader = [] {
		bbs::Host Host = MakeHost();
		Host.GroupSystems = true;
		Host.UserGroup = bbs::Group{"wolves", "Wolves", true};
		return Host;
	};
	std::optional<bbs::Session> D(std::in_place, T.Store, MakeLeader(), Alex, bbs::Device{"Tiny", 1, 1});
	FRandomStream Random(12345);
	const char32_t Keys[] = {U'b', U'm', U'o', U'n', U'p', U'r', U'w', U'd', U'h', U's', U'#', U'1', U'\x4E2D', 0xD800, 0, 7};
	for (int32 i = 0; i < 20000; ++i)
	{
		D->Key(Random.RandRange(0, 1) ? Keys[Random.RandRange(0, 15)] : static_cast<char32_t>(0xE001 + Random.RandRange(0, 23)));
		if (Random.RandRange(0, 9) == 0)
		{
			D->Key(static_cast<char32_t>(Random.RandRange(1, 27)));
		}
		if (Random.RandRange(0, 99) == 0)
		{
			D->Paste(Random.RandRange(0, 1) ? "\x1b[5;99H\x1b[1;31;44mX\x1b[999B\x1b[\x1b[38;5m|" : "Some |12words\r\n\tand more");
		}
		if (D->Closed())
		{
			D.emplace(T.Store, MakeLeader(), Alex, bbs::Device{"Tiny", Random.RandRange(1, 140), Random.RandRange(1, 70)});
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBbsNewsTest, "HeyoteBBS.News", Flags)
bool FBbsNewsTest::RunTest(const FString&)
{
	FTestBoard T;
	if (!TestTrue("Opens", T.Open()))
	{
		return false;
	}
	const bbs::User Alex{T.Store.Login(TEXT("a"), TEXT("Alex")), "Alex"};
	const int64 Blake = T.Store.Login(TEXT("b"), TEXT("Blake"));
	TestEqual("Finds who was here before", T.Store.FindPlayer(TEXT("b")), Blake);
	TestEqual("And adds nobody", T.Store.FindPlayer(TEXT("c")), int64(0));
	TestEqual("Nothing yet", T.Store.NewMail(Alex.Id), 0);

	T.Store.SendMail(Blake, Alex.Id, "One", "x");
	TestEqual("New mail", T.Store.NewMail(Alex.Id), 1);
	TestEqual("Not for whoever sent it", T.Store.NewMail(Blake), 0);
	T.Store.MarkSeen(Alex.Id, false, true);
	TestEqual("A device without mail doesn't show it", T.Store.NewMail(Alex.Id), 1);
	T.Store.MarkSeen(Alex.Id, true, false);
	TestEqual("They know of it", T.Store.NewMail(Alex.Id), 0);
	TestEqual("But haven't read it", T.Store.UnreadMail(Alex.Id), 1);
	T.Store.SendMail(Blake, Alex.Id, "Two", "x");
	TestEqual("Only the next", T.Store.NewMail(Alex.Id), 1);
	T.Store.ReadMail(Alex.Id, T.Store.Mail(Alex.Id)[0].Id);
	TestEqual("Read", T.Store.NewMail(Alex.Id), 0);

	const int64 Wolves = T.Store.CreateSystem("w", "Wolves");
	const int64 Den = T.Store.AddBoard(Wolves, "Den");
	T.Store.Post(Blake, Den, "Hunt", "x", "w");
	T.Store.Post(Blake, T.Store.Boards(Blake)[0].Id, "Elsewhere", "x", "w");
	TestEqual("Posts of the group", T.Store.NewPosts(Alex.Id, Wolves), 1);
	TestEqual("Not their own", T.Store.NewPosts(Blake, Wolves), 0);
	TestEqual("Not from before they came", T.Store.NewPosts(T.Store.Login(TEXT("c"), TEXT("Casey")), Wolves), 0);
	T.Store.SetBlocked(Alex.Id, Blake, true);
	TestEqual("Not from who they block", T.Store.NewPosts(Alex.Id, Wolves), 0);
	T.Store.SetBlocked(Alex.Id, Blake, false);

	bbs::Host Host = MakeHost();
	Host.GroupSystems = true;
	Host.UserGroup = bbs::Group{"w", "Wolves", false};
	Host.Notice = "TEST MODE: mail is NOT private. Anyone can log on with your name.";
	bbs::Device Tablet{"Tablet", 44, 20};
	T.Store.SetLevel(Alex.Id, bbs::level::Sysop);
	T.Store.SetGroup(Alex.Id, Host.UserGroup);
	T.Store.SetRights(Wolves, Alex.Id, bbs::right::All);
	bbs::Session A(T.Store, Host, Alex, Tablet);
	TestFalse("Not on their group's board", A.SawOwnSystem());
	TestTrue("Not silent at first", Shows(A, "Silent mode: off") && !T.Store.IsSilent(Alex.Id));
	A.Key('i');
	TestTrue("Silent", Shows(A, "Silent mode: on") && Shows(A, "No light or sound") && T.Store.IsSilent(Alex.Id));
	TestFalse("Only for them", T.Store.IsSilent(Blake));
	Tablet.HomeGroup = "w";
	bbs::Session B(T.Store, Host, Alex, Tablet);
	TestTrue("On their group's board", B.SawOwnSystem());
	TestTrue("Kept", Shows(B, "Silent mode: on"));
	T.Store.SetGroup(Alex.Id, bbs::Group{});
	// The longest menu there is, on the smallest screen.
	T.Store.SetGroup(Alex.Id, Host.UserGroup);
	A.Key('n');
	A.Key(bbs::key::Down);
	A.Key(bbs::key::Enter);
	TestTrue("All of the warning fits", Shows(A, "NOT private") && Shows(A, "with your name.") && Shows(A, "Log off"));

	const bbs::Screen Idle = bbs::DrawIdle("Hi", "Gate", false, "NEW MAIL");
	TestTrue("On the screen", Idle.Text().find("NEW MAIL") != std::string::npos && Idle.Text().find("READY") == std::string::npos);
	TestTrue("In use comes first", bbs::DrawIdle("Hi", "Gate", true, "NEW MAIL").Text().find("IN USE") != std::string::npos);
	const std::vector<int16_t> Chime = bbs::MakeChime();
	TestTrue("A short sound", Chime.size() > 4000 && Chime.size() < 22050 && Chime.front() == 0 && Chime.back() == 0);
	TestTrue("That can be heard", *std::max_element(Chime.begin(), Chime.end()) > 8000);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBbsTradeTest, "HeyoteBBS.Trade", Flags)
bool FBbsTradeTest::RunTest(const FString&)
{
	FTestBoard T;
	FBbsLimits Limits;
	Limits.OffersPerPlayer = 2;
	if (!TestTrue("Opens", T.Open(Limits)))
	{
		return false;
	}
	const bbs::User Alex{T.Store.Login(TEXT("steam:1|char:alex"), TEXT("Alex")), "Alex"};
	const bbs::User Blake{T.Store.Login(TEXT("b"), TEXT("Blake")), "Blake"};
	const bbs::User Casey{T.Store.Login(TEXT("c"), TEXT("Casey"), bbs::level::Moderator), "Casey"};
	const int64 Twin = T.Store.Login(TEXT("steam:1|char:twin"), TEXT("Twin"));
	bbs::Host Host = MakeHost();
	Host.MaxOffers = 2;
	int32 Written = 0;
	Host.Written = [&Written](int64_t, int64_t) { ++Written; };

	bbs::Session A(T.Store, Host, Alex, bbs::Device{"Terminal"});
	Type(A, "t");
	TestTrue("Empty", Shows(A, "Nothing here"));
	Type(A, "s\n");
	TestTrue("Needs an item", Shows(A, "Type what it is"));
	Type(A, "50 metal\n");
	TestTrue("Asks the price", Shows(A, "What you ask for it") && Shows(A, "Selling: 50 metal"));
	Type(A, "200 hide\n");
	TestTrue("Listed", Shows(A, "It is on the trade board") && Shows(A, "SELL 50 metal") && Shows(A, "200 hide") && Written == 1);
	Type(A, "wNarcotics\n\n");
	TestTrue("Wanted, with no price", Shows(A, "WANT Narcotics") && Shows(A, "make an offer"));
	Type(A, "sOne more\n\n");
	TestTrue("No more than that", Shows(A, "You can have 2 at a time") && T.Store.Offers(Alex.Id).size() == 2);
	TestFalse("Nor with another character", T.Store.AddOffer(Twin, false, "Twin's", ""));
	Type(A, "\na");
	TestTrue("Can't answer their own", Shows(A, "This is your own"));
	Type(A, "qv");
	TestTrue("For sale", Shows(A, "50 metal") && !Shows(A, "Narcotics"));
	Type(A, "v");
	TestTrue("Wanted only", !Shows(A, "50 metal") && Shows(A, "Narcotics"));

	bbs::Session B(T.Store, Host, Blake, bbs::Device{"Tablet", 44, 20});
	Type(B, "tfHIDE\n");
	TestTrue("Finds by price too", Shows(B, "50 metal") && !Shows(B, "Narcotics"));
	Type(B, "\ndd");
	TestTrue("Not another's", Shows(B, "only take down your own") && T.Store.Offers(Blake.Id).size() == 2);
	Type(B, "a");
	TestTrue("Goes right to the message", Shows(B, "Re: Selling: 50 metal"));
	Type(B, "I have the hide.");
	B.Key(bbs::key::Send);
	TestTrue("Back at the trade board", Shows(B, "Sent to Alex") && Shows(B, "Trade board"));
	TestEqual("Alex has it", T.Store.UnreadMail(Alex.Id), 1);
	Type(B, "\n!!");
	TestTrue("Reported", Shows(B, "Thank you"));
	Type(B, "qqq");
	TestTrue("Out of the search, then out", Shows(B, "Log off"));

	bbs::Session C(T.Store, Host, Casey, bbs::Device{"Terminal"});
	Type(C, "s\n\n");
	TestTrue("The report", Shows(C, "Alex") && Shows(C, "the trade board") && Shows(C, "50 metal") && Shows(C, "200 hide"));
	Type(C, "dd");
	TestTrue("Deleted", Shows(C, "Deleted.") && T.Store.Offers(Blake.Id).size() == 1);
	T.Store.SetMuted(Blake.Id, 60);
	Type(B, "ts");
	TestTrue("Muted", Shows(B, "You are muted"));

	T.Store.SetBlocked(Blake.Id, Alex.Id, true);
	TestEqual("Not from who they block", static_cast<int32>(T.Store.Offers(Blake.Id).size()), 0);
	T.Store.DeletePostsOf(Alex.Id);
	TestEqual("Gone with their posts", static_cast<int32>(T.Store.Offers(Alex.Id).size()), 0);
	Host.MaxOffers = 0;
	bbs::Session D(T.Store, Host, Alex, bbs::Device{"Terminal"});
	TestFalse("No trade board", Shows(D, "Trade board"));

	T.Store.Close();
	Limits.OfferDays = 0;
	T.Open(Limits);
	T.Store.AddOffer(Blake.Id, false, "Old", "");
	TestEqual("Over", static_cast<int32>(T.Store.Offers(Casey.Id).size()), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBbsPollTest, "HeyoteBBS.Poll", Flags)
bool FBbsPollTest::RunTest(const FString&)
{
	FTestBoard T;
	if (!TestTrue("Opens", T.Open()))
	{
		return false;
	}
	const bbs::User Alex{T.Store.Login(TEXT("steam:1|char:alex"), TEXT("Alex")), "Alex"};
	const bbs::User Twin{T.Store.Login(TEXT("steam:1|char:twin"), TEXT("Twin")), "Twin"};
	const bbs::User Blake{T.Store.Login(TEXT("b"), TEXT("Blake")), "Blake"};
	bbs::Session A(T.Store, MakeHost(), Alex, bbs::Device{"Terminal"});
	Type(A, "b\nvWhere to hunt?\n");
	TestTrue("First choice", Shows(A, "Poll: Where to hunt?") && Shows(A, "Choice 1:"));
	Type(A, "North\n\n");
	TestTrue("One isn't enough", Shows(A, "needs two choices"));
	Type(A, "North\n");
	TestTrue("Not twice", Shows(A, "You have that one already"));
	for (int32 i = 0; i < 5; ++i)
	{
		A.Key(bbs::key::Back);
	}
	Type(A, "South\n");
	TestTrue("Can be posted", Shows(A, "or nothing, to post it") && Shows(A, "2  South"));
	Type(A, "\n");
	TestTrue("Posted", Shows(A, "Posted. Open it to vote") && Shows(A, "Poll: Where to hunt?"));
	const int64 General = T.Store.Boards(Alex.Id)[0].Id;
	const int64 Id = T.Store.Messages(Alex.Id, General)[0].Id;

	bbs::Session B(T.Store, MakeHost(), Blake, bbs::Device{"Tablet", 44, 20});
	Type(B, "b\n\n");
	TestTrue("No results before voting", Shows(B, "Press a number to vote") && Shows(B, "North") && Shows(B, "0 players have voted") && !Shows(B, "0%"));
	Type(B, "3");
	TestTrue("No such choice", T.Store.GetPoll(Blake.Id, Id)->Total() == 0);
	Type(B, "2");
	TestTrue("Voted", Shows(B, "Voted.") && Shows(B, ">2 South") && Shows(B, "100%") && Shows(B, "1 player has voted"));
	Type(B, "1");
	TestTrue("Changed, not added", Shows(B, ">1 North") && Shows(B, "1 player has voted"));

	Type(A, "\n2");
	TestTrue("Half each", Shows(A, "50%") && Shows(A, "2 players have voted"));
	B.Refresh();
	TestTrue("Others see it at once", Shows(B, "2 players have voted"));
	TestTrue("Another character can change it", T.Store.Vote(Twin.Id, Id, 0) && T.Store.GetPoll(Alex.Id, Id)->Mine == 0);
	TestEqual("But has no vote more", T.Store.GetPoll(Alex.Id, Id)->Total(), 2);
	Type(B, "!!");
	TestTrue("A report has the choices", T.Store.Reports().size() == 1 && T.Store.Reports()[0].Body == "1. North\n2. South");
	TestFalse("Others aren't polls", T.Store.Post(Alex.Id, General, "Plain", "x") && T.Store.GetPoll(Alex.Id, T.Store.Messages(Alex.Id, General)[0].Id).has_value());

	// On a tribe's board, visitors who can only read have no vote.
	bbs::Host Host = MakeHost();
	Host.GroupSystems = true;
	const int64 Wolves = T.Store.CreateSystem("w", "Wolves");
	T.Store.UpdateSystem(Wolves, "Wolves", bbs::Visitors::Read);
	const int64 Den = T.Store.AddBoard(Wolves, "Den");
	T.Store.Post(Alex.Id, Den, "Poll: War?", "1. Yes\n2. No", "w", {"Yes", "No"});
	const int64 War = T.Store.Messages(Alex.Id, Den)[0].Id;
	bbs::Session V(T.Store, Host, Blake, bbs::Device{"Terminal", 80, 25, {}, true, true, true, "w"});
	Type(V, "b\n\n1");
	TestTrue("Visitors can't", Shows(V, "Visitors can't vote here") && T.Store.GetPoll(Blake.Id, War)->Total() == 0);
	Host.UserGroup = bbs::Group{"w", "Wolves", false};
	bbs::Session M(T.Store, Host, Blake, bbs::Device{"Terminal", 80, 25, {}, true, true, true, "w"});
	Type(M, "b\n\n1");
	TestTrue("Members can", Shows(M, "Voted.") && T.Store.GetPoll(Blake.Id, War)->Total() == 1);

	T.Store.ForgetPlayer(Blake.Id);
	TestEqual("Forgotten", T.Store.GetPoll(Alex.Id, Id)->Total(), 1);
	T.Store.DeleteMessage(Id);
	TestFalse("Gone with the message", T.Store.GetPoll(Alex.Id, Id).has_value());

	T.Store.Close();
	FBbsLimits Limits;
	Limits.PollDays = 0;
	T.Open(Limits);
	T.Store.Post(Alex.Id, General, "Poll: Late?", "1. Yes\n2. No", "", {"Yes", "No"});
	TestFalse("Too late", T.Store.Vote(Alex.Id, T.Store.Messages(Alex.Id, General)[0].Id, 0));
	bbs::Session L(T.Store, MakeHost(), Twin, bbs::Device{"Terminal"});
	Type(L, "b\n\n1");
	TestTrue("It says so", Shows(L, "This poll has ended") && Shows(L, "It ended") && Shows(L, "0%"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBbsCalendarTest, "HeyoteBBS.Calendar", Flags)
bool FBbsCalendarTest::RunTest(const FString&)
{
	// Thursday 17 December 2026, 18:30 UTC.
	const int64 Then = FDateTime(2026, 12, 17, 18, 30).ToUnixTimestamp();
	const auto Reads = [Then](const char* Text, const FDateTime& As) { return bbs::ReadTime(Text, Then) == As.ToUnixTimestamp(); };
	TestTrue("Full", Reads("2026-12-24 18:00", FDateTime(2026, 12, 24, 18, 0)));
	TestTrue("Without the year", Reads("12-24 18:00", FDateTime(2026, 12, 24, 18, 0)));
	TestTrue("Next year", Reads("1-2 8:05", FDateTime(2027, 1, 2, 8, 5)));
	TestTrue("Later today", Reads("19:00", FDateTime(2026, 12, 17, 19, 0)));
	TestTrue("Tomorrow", Reads("18:30", FDateTime(2026, 12, 18, 18, 30)));
	TestTrue("From now", Reads("2H", FDateTime(2026, 12, 17, 20, 30)) && Reads("45m", FDateTime(2026, 12, 17, 19, 15)) && Reads("3d", FDateTime(2026, 12, 20, 18, 30)));
	for (const char* Wrong : {"", "soon", "24:00", "12:60", "2-30 12:00", "2026-13-01 12:00", "12-24", "99999d", "-5m", "18.00"})
	{
		TestFalse(FString(TEXT("Not a time: ")) + Wrong, bbs::ReadTime(Wrong, Then).has_value());
	}
	TestTrue("How long", bbs::HowLong(59) == "0 min" && bbs::HowLong(3600) == "1 h" && bbs::HowLong(5 * 3600 + 120) == "5 h 2 min" && bbs::HowLong(86400 * 2 + 7300) == "2 d 2 h");

	FTestBoard T;
	if (!TestTrue("Opens", T.Open()))
	{
		return false;
	}
	const bbs::User Alex{T.Store.Login(TEXT("a"), TEXT("Alex")), "Alex"};
	const bbs::User Blake{T.Store.Login(TEXT("b"), TEXT("Blake")), "Blake"};
	const bbs::User Sam{T.Store.Login(TEXT("s"), TEXT("Sam"), bbs::level::Moderator), "Sam"};
	bbs::Host Host = MakeHost();
	Host.GroupSystems = true;
	const int64 Wolves = T.Store.CreateSystem("w", "Wolves");
	bbs::Host Leads = Host;
	Leads.UserGroup = bbs::Group{"w", "Wolves", true};
	bbs::Host Member = Host;
	Member.UserGroup = bbs::Group{"w", "Wolves", false};

	bbs::Session A(T.Store, Leads, Alex, bbs::Device{"Terminal"});
	Type(A, "c");
	TestTrue("Empty", Shows(A, "Nothing is planned") && Shows(A, "A:Add an event"));
	Type(A, "aBoss fight\n");
	TestTrue("Asks when", Shows(A, "When, in UTC?") && Shows(A, "It is now"));
	TestTrue("Zones", bbs::ReadZone("") == 0 && bbs::ReadZone("utc") == 0 && bbs::ReadZone("+2") == 120 && bbs::ReadZone("-6") == -360 && bbs::ReadZone("UTC +5:30") == 330 && bbs::ReadZone("9") == 540 &&
						 !bbs::ReadZone("15") && !bbs::ReadZone("-13") && !bbs::ReadZone("2:75") && !bbs::ReadZone("east") && bbs::ZoneName(0) == "UTC" && bbs::ZoneName(-210) == "UTC-3:30" && bbs::ZoneName(60) == "UTC+1");
	Type(A, "whenever\n");
	TestTrue("Not a time", Shows(A, "That isn't a time"));
	for (int32 i = 0; i < 8; ++i)
	{
		A.Key(bbs::key::Back);
	}
	Type(A, "10m\n");
	TestTrue("Asks where", Shows(A, "Where, and what to bring") && (Shows(A, "in 9 min") || Shows(A, "in 10 min")));
	Type(A, "Red obelisk\n");
	TestTrue("Added to their own tribe's", Shows(A, "It is on the calendar") && Shows(A, "*in") && Shows(A, "Boss fight") && Shows(A, "Wolves"));

	bbs::Session Out(T.Store, Host, Blake, bbs::Device{"Terminal"});
	Type(Out, "c");
	TestTrue("Others don't see it", Shows(Out, "Nothing is planned") && !Shows(Out, "A:Add"));
	Type(Out, "a");
	TestTrue("Nor add to the server's", Shows(Out, "Only moderators"));

	T.Store.SetGroup(Blake.Id, Member.UserGroup);
	bbs::Session B(T.Store, Member, Blake, bbs::Device{"Tablet", 44, 20});
	TestTrue("Not coming yet", T.Store.SoonEvent(Blake.Id).IsEmpty());
	Type(B, "c\n");
	TestTrue("Read", Shows(B, "Boss fight") && Shows(B, "Red obelisk") && Shows(B, "Coming (1): Alex"));
	Type(B, "c");
	TestTrue("Coming", Shows(B, "You will be reminded") && Shows(B, "Coming (2): Alex, Blake"));
	TestEqual("Reminded", T.Store.SoonEvent(Blake.Id), FString(TEXT("Boss fight")));
	Type(B, "dd");
	TestTrue("Not theirs to delete", Shows(B, "only take off your own"));
	Type(B, "!!qa");
	TestTrue("No right to add", Shows(B, "Only moderators can add"));
	T.Store.SetRights(Wolves, Blake.Id, bbs::right::Announce);
	Type(B, "a");
	TestTrue("With the right", Shows(B, "Add to the calendar of Wolves"));
	B.Key(bbs::key::Escape);
	T.Store.SetGroup(Blake.Id, bbs::Group{});
	TestTrue("Left the tribe, so no reminder", T.Store.SoonEvent(Blake.Id).IsEmpty());

	bbs::Session S(T.Store, Host, Sam, bbs::Device{"Terminal"});
	Type(S, "caServer restart\n3d\n\n");
	TestTrue("On the server's", Shows(S, "It is on the calendar") && Shows(S, "Server restart"));
	Type(S, "qs\n\n");
	TestTrue("The report", Shows(S, "the calendar of Wolves") && Shows(S, "Boss fight"));
	Type(S, "dd");
	TestTrue("Deleted", Shows(S, "Deleted."));
	Type(Out, "qc");
	TestTrue("Everyone sees the server's", Shows(Out, "Server restart") && !Shows(Out, "Boss fight"));

	// A board that joins another brings its events.
	const int64 Foxes = T.Store.CreateSystem("f", "Foxes");
	const int64 Soon = FDateTime::UtcNow().ToUnixTimestamp() + 600;
	T.Store.AddEvent(Alex.Id, Wolves, "Hunt", "", Soon);
	T.Store.MoveSystem(Wolves, "f");
	TestEqual("Moved", static_cast<int32>(T.Store.Events(Alex.Id, {Foxes}).size()), 1);
	T.Store.SetBlocked(Blake.Id, Alex.Id, true);
	TestEqual("Not from who they block", static_cast<int32>(T.Store.Events(Blake.Id, {Foxes}).size()), 0);
	T.Store.DeleteSystem(Foxes);
	TestTrue("Gone with the board", T.Store.Events(Alex.Id, {Foxes}).empty() && T.Store.SoonEvent(Alex.Id).IsEmpty());
	T.Store.AddEvent(Alex.Id, 1, "Long over", "", Soon - 86400);
	TestEqual("Not when it is over", static_cast<int32>(T.Store.Events(Alex.Id, {1}).size()), 1);
	for (int32 i = 0; i < 18; ++i)
	{
		T.Store.AddEvent(Alex.Id, 1, "Filler", "", Soon);
	}
	TestFalse("Full", T.Store.AddEvent(Alex.Id, 1, "One more", "", Soon) && T.Store.AddEvent(Alex.Id, 1, "And more", "", Soon));
	T.Store.ForgetPlayer(Alex.Id);
	TestEqual("Forgotten", static_cast<int32>(T.Store.Events(Blake.Id, {1}).size()), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBbsGroupLogTest, "HeyoteBBS.GroupLog", Flags)
bool FBbsGroupLogTest::RunTest(const FString&)
{
	const bbs::GroupLine Rex = bbs::ReadLogLine("Day 12, 03:04:05: <RichColor Color=\"1, 0, 0, 1\">Your Rex - Lvl 150 was killed by a Raptor - Lvl 20!</>");
	TestTrue("Without the time and colors", Rex.Text == "Your Rex - Lvl 150 was killed by a Raptor - Lvl 20!" && Rex.Kind == bbs::LogKind::Death);
	TestTrue("Kinds", bbs::ReadLogLine("Your Stone Wall was destroyed!").Kind == bbs::LogKind::Destroyed && bbs::ReadLogLine("Alex Tamed a Dodo - Lvl 5").Kind == bbs::LogKind::Tame &&
						  bbs::ReadLogLine("Alex was added to the Tribe").Kind == bbs::LogKind::Other);
	TestTrue("Not a time", bbs::ReadLogLine("Day of doom").Text == "Day of doom" && bbs::ReadLogLine(" \x1b[31m\n").Text == "[31m" && bbs::ReadLogLine("Day 1: ").Text.empty());
	std::vector<bbs::GroupLine> Many;
	for (int32 i = 0; i < 100; ++i)
	{
		Many.push_back({bbs::LogKind::Destroyed, "Wall number " + std::to_string(i), 1});
	}
	Many.push_back({bbs::LogKind::Death, "Alex died", 2});
	const std::string Long = bbs::WriteLogReport(Many, 500);
	TestTrue("Short enough, and says what is missing", Long.size() <= 500 && Long.starts_with("Deaths: 2\n  Alex died (2 times)\n\nDestroyed: 100\n") && Long.find(" more\n") != std::string::npos);

	FTestBoard T;
	if (!TestTrue("Opens", T.Open()))
	{
		return false;
	}
	const bbs::User Alex{T.Store.Login(TEXT("a"), TEXT("Alex")), "Alex"};
	const bbs::User Blake{T.Store.Login(TEXT("b"), TEXT("Blake")), "Blake"};
	const bbs::User Sam{T.Store.Login(TEXT("s"), TEXT("Sam"), bbs::level::Sysop), "Sam"};
	bbs::Host Host = MakeHost();
	Host.GroupSystems = true;
	Host.HasGroupLog = true;
	const int64 Wolves = T.Store.CreateSystem("w", "Wolves");
	T.Store.AddBoard(Wolves, "General");
	// Even where visitors may do everything.
	T.Store.UpdateSystem(Wolves, "Wolves", bbs::Visitors::Post);
	bbs::Host Leads = Host;
	Leads.UserGroup = bbs::Group{"w", "Wolves", true};
	T.Store.SetGroup(Alex.Id, Leads.UserGroup);

	const int64 Now = FDateTime::UtcNow().ToUnixTimestamp();
	const int64 Today = Now / 86400;
	TestFalse("Nothing told yet", T.Store.HasGroupLog());
	for (int32 i = 0; i < 3; ++i)
	{
		T.Store.AddLog(TEXT("w"), Rex, Now - 86400);
	}
	T.Store.AddLog(TEXT("w"), bbs::ReadLogLine("Alex Tamed a Dodo"), Now - 86400);
	T.Store.AddLog(TEXT("w"), bbs::ReadLogLine("Alex Tamed a Raptor"), Now);
	T.Store.AddLog(TEXT("nobody"), Rex, Now - 86400);
	TestTrue("Told", T.Store.HasGroupLog());
	TestEqual("One post", T.Store.WriteLogReports(Today, 4000), 1);
	TestEqual("Only once", T.Store.WriteLogReports(Today, 4000), 0);
	const std::vector<bbs::Board> Own = T.Store.Boards(Alex.Id, Wolves);
	if (!TestTrue("Its own board", Own.size() == 2 && Own[1].Name == "Tribe log" && Own[1].MembersOnly && Own[1].ReadOnly && Own[1].Unread == 1))
	{
		return false;
	}
	TestEqual("The light tells", T.Store.NewPosts(Alex.Id, Wolves), 1);

	bbs::Device Device{"Terminal", 80, 25, {}, true, true, true, "w"};
	bbs::Session A(T.Store, Leads, Alex, Device);
	Type(A, "b");
	A.Key(bbs::key::Down);
	Type(A, "\n\n");
	TestTrue("Members read it", Shows(A, "What happened on") && Shows(A, "Deaths: 3") && Shows(A, "(3 times)") && Shows(A, "Tamed: 1") && !Shows(A, "Raptor\n"));
	Type(A, "m");
	TestTrue("No mail to it", Shows(A, "There is nobody to write to"));

	// Nobody else, also not the staff, and not a member who has left.
	TestEqual("Visitors don't", static_cast<int32>(T.Store.Boards(Blake.Id, Wolves).size()), 1);
	TestEqual("Nor the sysop", static_cast<int32>(T.Store.Boards(Sam.Id, Wolves).size()), 1);
	bbs::Session V(T.Store, Host, Blake, Device);
	Type(V, "b");
	TestTrue("Not in the list", Shows(V, "General") && !Shows(V, "Tribe log"));
	T.Store.UpdateBoard(Own[1].Id, true, true);
	TestTrue("Can't be shared", T.Store.NetworkBoards(1).empty());
	T.Store.SetCarried(1, Own[1].Id, true);
	TestEqual("Nor carried", static_cast<int32>(T.Store.Boards(Blake.Id, 1).size()), 2);
	T.Store.SetGroup(Alex.Id, bbs::Group{});
	TestEqual("Left", static_cast<int32>(T.Store.Boards(Alex.Id, Wolves).size()), 1);
	T.Store.SetGroup(Alex.Id, Leads.UserGroup);
	TestTrue("Not a player", T.Store.FindUsers("The log").empty() && T.Store.Players("The log").empty());

	// Late news is for the next report, so that each day has one.
	T.Store.AddLog(TEXT("w"), bbs::ReadLogLine("Late Dodo died"), Now - 86400);
	TestEqual("Still one", T.Store.WriteLogReports(Today, 4000), 0);
	TestEqual("The next day", T.Store.WriteLogReports(Today + 1, 4000), 1);
	const int64 Second = T.Store.Messages(Alex.Id, Own[1].Id)[0].Id;
	const auto Post = T.Store.Read(Alex.Id, Second);
	TestTrue("Both", Post && Post->Body.find("Late Dodo") != std::string::npos && Post->Body.find("Raptor") != std::string::npos);

	// The leader turns them off and on.
	bbs::Session M(T.Store, Leads, Alex, Device);
	Type(M, "r");
	TestTrue("Offered", Shows(M, "L:Stop reports"));
	Type(M, "l");
	TestTrue("Off", Shows(M, "No more posts") && !T.Store.LogReports(Wolves));
	T.Store.AddLog(TEXT("w"), Rex, Now);
	TestEqual("None", T.Store.WriteLogReports(Today + 5, 4000), 0);
	Type(M, "l");
	T.Store.AddLog(TEXT("w"), Rex, Now);
	TestEqual("On again", T.Store.WriteLogReports(Today + 5, 4000), 1);
	TestEqual("On the same board", static_cast<int32>(T.Store.Boards(Alex.Id, Wolves).size()), 2);
	T.Store.DeleteBoard(Own[1].Id);
	T.Store.AddLog(TEXT("w"), Rex, Now);
	TestEqual("None once it is deleted", T.Store.WriteLogReports(Today + 9, 4000), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBbsReadOnlyTest, "HeyoteBBS.ReadOnly", Flags)
bool FBbsReadOnlyTest::RunTest(const FString&)
{
	FTestBoard T;
	if (!TestTrue("Opens", T.Open()))
	{
		return false;
	}
	const bbs::User Alex{T.Store.Login(TEXT("a"), TEXT("Alex")), "Alex"};
	const bbs::User Blake{T.Store.Login(TEXT("b"), TEXT("Blake")), "Blake"};
	const int64 General = T.Store.Boards(Alex.Id, 1)[0].Id;
	T.Store.Post(Alex.Id, General, "Poll: Hunt?", "1. Yes\n2. No", "", {"Yes", "No"});
	T.Store.AddEvent(Alex.Id, 1, "Boss fight", "", FDateTime::UtcNow().ToUnixTimestamp() + 600);
	T.Store.CreateSystem("w", "Wolves");
	bool bBought = false;
	bbs::Host Host = MakeHost();
	Host.GroupSystems = true;
	Host.UserGroup = bbs::Group{"w", "Wolves", true};
	Host.ReadOnlyReason = [&bBought] { return bBought ? std::string() : std::string("Buy it to write."); };
	const auto Try = [&](const char* Keys) {
		bbs::Session S(T.Store, Host, Blake, bbs::Device{"Terminal"});
		Type(S, Keys);
		return Shows(S, "Buy it to write.");
	};
	for (const char* Keys : {"b\np", "b\nv", "b\n\nr", "b\n\nm", "mw", "ts", "ca"})
	{
		TestTrue(FString(TEXT("Can't write: ")) + FString(Keys).Replace(TEXT("\n"), TEXT(" Enter ")), Try(Keys));
	}
	bbs::Session S(T.Store, Host, Blake, bbs::Device{"Terminal"});
	Type(S, "b\n\n");
	TestTrue("Reads", Shows(S, "Poll: Hunt?") && Shows(S, "Yes"));
	Type(S, "1");
	TestTrue("Votes", Shows(S, "Voted."));
	Type(S, "!!");
	TestEqual("Reports", static_cast<int32>(T.Store.Reports().size()), 1);
	Type(S, "qqqc\nc");
	TestTrue("Comes", Shows(S, "You are coming"));
	bBought = true;
	TestFalse("Writes once it is bought", Try("b\np"));

	// Who could write when they started, but no longer.
	bbs::Session W(T.Store, Host, Blake, bbs::Device{"Terminal"});
	Type(W, "b\npHello\nText");
	bBought = false;
	W.Key(bbs::key::Send);
	TestTrue("Nothing is sent", Shows(W, "Buy it to write.") && T.Store.Messages(Alex.Id, General).size() == 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBbsWhatsNewTest, "HeyoteBBS.WhatsNew", Flags)
bool FBbsWhatsNewTest::RunTest(const FString&)
{
	FTestBoard T;
	if (!TestTrue("Opens", T.Open()))
	{
		return false;
	}
	const bbs::User Alex{T.Store.Login(TEXT("a"), TEXT("Alex")), "Alex"};
	const bbs::User Blake{T.Store.Login(TEXT("b"), TEXT("Blake")), "Blake"};
	const int64 General = T.Store.Boards(Alex.Id, 1)[0].Id;
	const int64 Now = FDateTime::UtcNow().ToUnixTimestamp();
	bbs::Host Host = MakeHost();
	Host.NewsFirst = true;
	Host.GroupSystems = true;
	Host.UserGroup = bbs::Group{"w", "Wolves", false};
	const bbs::Device Device{"Terminal"};
	{
		bbs::Session S(T.Store, Host, Blake, Device);
		TestTrue("Nothing new, so the menu", Shows(S, "Message boards"));
		Type(S, "w");
		TestTrue("It says so", Shows(S, "Nothing is new."));
		Type(S, "q");
		TestTrue("Back to the menu", Shows(S, "Message boards") && !S.Closed());
	}

	for (int32 i = 1; i <= 5; ++i)
	{
		T.Store.SendMail(Alex.Id, Blake.Id, "Letter " + std::to_string(i), "Text");
	}
	T.Store.Post(Alex.Id, General, "Water", "Who has some?");
	T.Store.Post(Alex.Id, General, "Poll: Hunt?", "1. Yes\n2. No", "", {"Yes", "No"});
	T.Store.AddEvent(Alex.Id, 1, "Boss fight", "", Now + 7260);
	T.Store.AddEvent(Alex.Id, 1, "Next week", "", Now + 7 * 86400);
	const int64 Wolves = T.Store.CreateSystem("w", "Wolves");
	T.Store.Post(Alex.Id, T.Store.AddBoard(Wolves, "Den"), "Raid", "x", "w");

	bbs::Session S(T.Store, Host, Blake, Device);
	TestTrue("Comes first", Shows(S, "CONNECT") && !Shows(S, "Message boards"));
	TestTrue("The newest mail", Shows(S, "Alex: Letter 5") && Shows(S, "Alex: Letter 3") && !Shows(S, "Letter 2") && Shows(S, "and 2 more"));
	TestTrue("The event that is soon", Shows(S, "In 2 h") && Shows(S, "Boss fight") && !Shows(S, "Next week"));
	TestTrue("The poll and the boards", Shows(S, "Poll     Hunt?") && Shows(S, "General: 2 new") && Shows(S, "Wolves: 1 new"));
	TestFalse("Not the staff's", Shows(S, "to settle"));
	const auto Go = [&](int32 Row) {
		TUniquePtr<bbs::Session> Out = MakeUnique<bbs::Session>(T.Store, Host, Blake, Device);
		for (int32 i = 0; i < Row; ++i)
		{
			Out->Key(bbs::key::Down);
		}
		Out->Key(bbs::key::Enter);
		return Out;
	};
	// From the last to the first, so that what is read doesn't move the others.
	TestTrue("Opens their own board", Shows(*Go(7), "Wolves @"));
	TestTrue("Opens the board", Shows(*Go(6), "Water"));
	TestTrue("Opens the poll", Shows(*Go(5), "Press a number to vote"));
	TestTrue("Opens the event", Shows(*Go(4), "Coming (1): Alex"));
	TestTrue("Opens the mailbox", Shows(*Go(3), "Letter 1"));
	TestTrue("Opens the mail", Shows(*Go(0), "Letter 5") && T.Store.UnreadMail(Blake.Id) == 4);

	Type(S, "b");
	TestTrue("The menu's keys work", Shows(S, "General"));
	bbs::Session Q(T.Store, Host, Blake, Device);
	Type(Q, "q");
	TestTrue("Logs off", Q.Closed());
	bbs::Session E(T.Store, Host, Blake, Device);
	E.Key(bbs::key::Escape);
	TestTrue("To the menu", Shows(E, "Message boards") && !E.Closed());
	T.Store.Vote(Blake.Id, T.Store.Messages(Blake.Id, General)[0].Id, 0);
	Type(E, "w");
	TestFalse("Voted", Shows(E, "Hunt?"));

	bbs::Session NoMail(T.Store, Host, Blake, bbs::Device{"Board", 80, 25, {}, false, false});
	TestTrue("No mail where there is none, and no network", !Shows(NoMail, "Letter") && !Shows(NoMail, "Wolves: 1"));
	Host.Notice = "NOT private";
	TestTrue("A warning comes first", Shows(bbs::Session(T.Store, Host, Blake, Device), "NOT private"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBbsThreadTest, "HeyoteBBS.Threads", Flags)
bool FBbsThreadTest::RunTest(const FString&)
{
	FTestBoard T;
	if (!TestTrue("Opens", T.Open()))
	{
		return false;
	}
	const bbs::User Alex{T.Store.Login(TEXT("a"), TEXT("Alex")), "Alex"};
	const bbs::User Blake{T.Store.Login(TEXT("b"), TEXT("Blake")), "Blake"};
	const int64 General = T.Store.Boards(Alex.Id, 1)[0].Id;
	const int64 News = T.Store.Boards(Alex.Id, 1)[1].Id;
	const auto Subjects = [&](const bbs::User& Who) {
		FString Out;
		for (const bbs::Message& M : T.Store.Messages(Who.Id, General))
		{
			Out += UTF8_TO_TCHAR(M.Subject.c_str()) + FString(TEXT(","));
		}
		return Out;
	};
	const auto IdOf = [&](const char* Subject) {
		for (const bbs::Message& M : T.Store.Messages(Alex.Id, General))
		{
			if (M.Subject == Subject)
			{
				return static_cast<int64>(M.Id);
			}
		}
		return int64(0);
	};
	T.Store.Post(Alex.Id, General, "Water", "Where?");
	T.Store.Post(Alex.Id, General, "Raid", "Tonight");
	T.Store.Post(Blake.Id, General, "W1", "North", "", {}, IdOf("Water"));
	TestEqual("The answer brings it to the top", Subjects(Alex), FString(TEXT("Water,W1,Raid,")));
	// An answer to an answer is in the same conversation.
	T.Store.Post(Alex.Id, General, "W2", "Thanks", "", {}, IdOf("W1"));
	T.Store.Post(Blake.Id, General, "R1", "Yes", "", {}, IdOf("Raid"));
	TestEqual("Each in its own order", Subjects(Alex), FString(TEXT("Raid,R1,Water,W1,W2,")));
	T.Store.Post(Alex.Id, News, "Elsewhere", "x", "", {}, IdOf("Water"));
	TestTrue("Not on another board", T.Store.Messages(Alex.Id, News)[0].Thread == T.Store.Messages(Alex.Id, News)[0].Id);

	// Reading goes through one conversation, and then the next.
	const bbs::User Cleo{T.Store.Login(TEXT("c"), TEXT("Cleo")), "Cleo"};
	bbs::Session C(T.Store, MakeHost(), Cleo, bbs::Device{"Terminal"});
	Type(C, "b\n");
	TestTrue("Shows the number", Shows(C, "(+1) Raid") && Shows(C, "(+2) Water") && Shows(C, "  W1"));
	Type(C, "n");
	TestTrue("Starts with the oldest", Shows(C, "Where?"));
	Type(C, "n");
	TestTrue("Then its answer", Shows(C, "North"));
	Type(C, "nn");
	TestTrue("Then the next one", Shows(C, "Tonight"));
	Type(C, "p");
	TestTrue("And back", Shows(C, "Thanks"));
	Type(C, "nn");
	TestTrue("The last", Shows(C, "Yes"));
	Type(C, "n");
	TestTrue("No more", Shows(C, "top of the list"));
	Type(C, "qn");
	TestTrue("All read", Shows(C, "Nothing new."));

	// An answer from the screen.
	C.Key(bbs::key::Home);
	C.Key(bbs::key::Down);
	Type(C, "\nr");
	Type(C, "Me too");
	C.Key(bbs::key::Send);
	TestEqual("Under it", Subjects(Cleo), FString(TEXT("Raid,R1,Re: R1,Water,W1,W2,")));
	Type(C, "\n");
	TestTrue("It is selected", Shows(C, "Me too"));
	Type(C, "qpFresh\nNew one");
	C.Key(bbs::key::Send);
	TestTrue("A new one isn't an answer", Subjects(Cleo).StartsWith(TEXT("Fresh,Raid,")));

	// The first one may be gone, and pins go for the whole conversation.
	T.Store.SetPinned(IdOf("W1"), true);
	T.Store.DeleteMessage(IdOf("Water"));
	TestEqual("Still together", Subjects(Alex), FString(TEXT("W1,W2,Fresh,Raid,R1,Re: R1,")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBbsSearchTest, "HeyoteBBS.Search", Flags)
bool FBbsSearchTest::RunTest(const FString&)
{
	FTestBoard T;
	if (!TestTrue("Opens", T.Open()))
	{
		return false;
	}
	const bbs::User Alex{T.Store.Login(TEXT("a"), TEXT("Alex")), "Alex"};
	const bbs::User Blake{T.Store.Login(TEXT("b"), TEXT("Blake")), "Blake"};
	const int64 General = T.Store.Boards(Alex.Id, 1)[0].Id;
	const int64 News = T.Store.Boards(Alex.Id, 1)[1].Id;
	T.Store.Post(Alex.Id, General, "Water filters", "Who has some?");
	T.Store.Post(Alex.Id, General, "Trade", "I have WATER for 100% of you");
	T.Store.Post(Alex.Id, News, "Rules", "Keep the water clean");
	T.Store.Post(Alex.Id, General, "Other", "Nothing");
	T.Store.SendMail(Alex.Id, Blake.Id, "Secret", "The water is poisoned");
	// A board that Blake can't read.
	const int64 Wolves = T.Store.CreateSystem("w", "Wolves");
	T.Store.Post(Alex.Id, T.Store.AddBoard(Wolves, "Den"), "Wolf water", "x", "w");

	bbs::Session B(T.Store, MakeHost(), Blake, bbs::Device{"Terminal"});
	Type(B, "bf");
	TestTrue("Asks", Shows(B, "Find messages on"));
	Type(B, "w\n");
	TestTrue("One letter isn't enough", Shows(B, "two letters"));
	Type(B, "ater\n");
	TestTrue("On all boards, in subject and text", Shows(B, "3 with: water") && Shows(B, "Water filters") && Shows(B, "Trade") && Shows(B, "Rules") && Shows(B, "News") && !Shows(B, "Other"));
	TestTrue("Not mail, nor what they can't read", !Shows(B, "Secret") && !Shows(B, "Wolf"));
	Type(B, "\n");
	TestTrue("Opens it", Shows(B, "Keep the water clean"));
	Type(B, "q");
	TestTrue("Back to what was found", Shows(B, "3 with: water"));
	Type(B, "f100%\n");
	TestTrue("Any characters", Shows(B, "1 with: 100%"));
	Type(B, "fzebra\n");
	TestTrue("Nothing", Shows(B, "Nothing was found"));
	Type(B, "falex\n");
	TestTrue("By name", Shows(B, "4 with: alex"));
	Type(B, "qqmfpoison\n");
	TestTrue("Mail", Shows(B, "1 with: poison") && Shows(B, "Secret"));
	Type(B, "\n");
	TestTrue("Opens the mail", Shows(B, "The water is poisoned"));
	TestTrue("Only their own", T.Store.Search(Alex.Id, {}, "poison").empty());
	T.Store.SetBlocked(Blake.Id, Alex.Id, true);
	TestTrue("Not from who they block", T.Store.Search(Blake.Id, {General, News}, "water").empty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBbsAnnounceTest, "HeyoteBBS.Announce", Flags)
bool FBbsAnnounceTest::RunTest(const FString&)
{
	FTestBoard T;
	if (!TestTrue("Opens", T.Open()))
	{
		return false;
	}
	const bbs::User Sam{T.Store.Login(TEXT("s"), TEXT("Sam"), bbs::level::Moderator), "Sam"};
	const bbs::User Alex{T.Store.Login(TEXT("a"), TEXT("Alex")), "Alex"};
	const bbs::Device Device{"Terminal"};
	bbs::Session A(T.Store, MakeHost(), Alex, Device);
	TestFalse("Nothing to see", Shows(A, "Announcements"));
	Type(A, "a");
	TestTrue("Nor to open", Shows(A, "Message boards"));

	bbs::Session S(T.Store, MakeHost(), Sam, Device);
	Type(S, "a");
	TestTrue("None yet", Shows(S, "There are none now"));
	Type(S, "a");
	TestTrue("To everyone", Shows(S, "To all players"));
	Type(S, "Restart at noon\nSave your things");
	S.Key(bbs::key::Send);
	TestTrue("Sent", Shows(S, "Every player will see it once") && Shows(S, "Restart at noon"));
	Type(S, "aNew rules");
	S.Key(bbs::key::Send);
	TestTrue("Whoever wrote it has seen it", T.Store.NewAnnouncement(Sam.Id).IsEmpty());
	TestEqual("Others are told of the newest", T.Store.NewAnnouncement(Alex.Id), FString(TEXT("New rules")));

	TestEqual("Also those who never logged on", T.Store.NewAnnouncement(0), FString(TEXT("New rules")));

	T.Store.SendMail(Sam.Id, Alex.Id, "Hello", "x");
	bbs::Host Host = MakeHost();
	Host.NewsFirst = true;
	{
		bbs::Session B(T.Store, Host, Alex, Device);
		TestTrue("The oldest first", Shows(B, "Restart at noon") && Shows(B, "Save your things") && !Shows(B, "New rules"));
		Type(B, "b");
		TestTrue("Not any key", Shows(B, "Press Enter") && Shows(B, "Save your things"));
		Type(B, "\n");
		TestTrue("Then the next", Shows(B, "New rules"));
	}
	{
		bbs::Session B(T.Store, Host, Alex, Device);
		TestTrue("What wasn't read comes again", Shows(B, "New rules") && !Shows(B, "Restart"));
		Type(B, "\n");
		TestTrue("Then what is new", Shows(B, "Sam: Hello"));
	}
	bbs::Session B(T.Store, MakeHost(), Alex, Device);
	TestTrue("Only once", Shows(B, "Message boards") && T.Store.NewAnnouncement(Alex.Id).IsEmpty());
	Type(B, "a");
	TestTrue("They can be read again", Shows(B, "Restart at noon") && Shows(B, "New rules") && !Shows(B, "A:Write") && !Shows(B, "Sam"));
	Type(B, "add");
	TestEqual("But not changed", static_cast<int32>(T.Store.Announcements().size()), 2);
	Type(B, "\n");
	TestTrue("Reads one", Shows(B, "To all players"));

	Type(S, "dd");
	TestTrue("Taken back", Shows(S, "Taken back") && T.Store.Announcements().size() == 1 && T.Store.Announcements()[0].Text.starts_with("Restart"));
	const bbs::User Newcomer{T.Store.Login(TEXT("n"), TEXT("Newt")), "Newt"};
	TestTrue("New players see what still counts", Shows(bbs::Session(T.Store, MakeHost(), Newcomer, Device), "Restart at noon"));
	T.Store.Close();
	FBbsLimits Limits;
	Limits.AnnouncementDays = 0;
	T.Open(Limits);
	T.Store.Announce(Sam.Id, "Over");
	TestEqual("Not when it is over", static_cast<int32>(T.Store.Announcements().size()), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBbsLanguageTest, "HeyoteBBS.Languages", Flags)
bool FBbsLanguageTest::RunTest(const FString&)
{
	TestTrue("Same gaps", bbs::FitsEnglish("{0} in {1}", "In {1}: {0}"));
	TestFalse("A lost gap", bbs::FitsEnglish("{0} in {1}", "{0}"));
	TestFalse("Another key", bbs::FitsEnglish("Q:Back", "Z:Zurück"));
	TestTrue("The same keys", bbs::FitsEnglish("Enter:Open  Q:Back", "Enter:Öffnen  Q:Zurück"));
	// What is put in a gap isn't looked at again.
	TestTrue("Only its own gaps", bbs::FillIn("{0} and {1}", {"{1}", "x"}) == "{1} and x");
	std::vector<std::string> Bad;
	const bbs::Language Read = bbs::ReadLanguage("xx", "# A note\n\"English\" = \"Test\"\r\n\"Posted.\" = \"A \\\"b\\\"\"\n\"To {0}\" = \"To\"\nnothing", &Bad);
	TestTrue("Reads a file", Read.Name == "Test" && Read.Get("Posted.") == "A \"b\"" && Read.Get("To {0}") == "To {0}");
	TestEqual("Says what doesn't fit", static_cast<int32>(Bad.size()), 2);

	const std::vector<bbs::Language>& All = GetBbsLanguages();
	TestEqual("Those in the plugin", static_cast<int32>(All.size()), 3);
	for (const bbs::Language& L : All)
	{
		TestEqual(FString(UTF8_TO_TCHAR(L.Code.c_str())) + TEXT(" has them all"), static_cast<int32>(L.Texts.size()), 546);
	}

	FTestBoard T;
	if (!TestTrue("Opens", T.Open()))
	{
		return false;
	}
	const bbs::User Alex{T.Store.Login(TEXT("a"), TEXT("Alex")), "Alex"};
	const bbs::Device Device{"Terminal"};
	T.Store.Post(Alex.Id, T.Store.Boards(Alex.Id, 1)[0].Id, "Private mail", "{0}");
	bbs::Host Host = MakeHost();
	Host.Languages = &All;
	Host.GameLanguage = "de";
	{
		bbs::Session A(T.Store, Host, Alex, Device);
		TestTrue("What their game is in", Shows(A, "Nachrichtenbretter") && Shows(A, "Deutsch"));
		Type(A, "b\n");
		TestTrue("Not what players wrote", Shows(A, "Private mail") && Shows(A, "Zurück"));
		Type(A, "\n");
		TestTrue("Nor what is in it", Shows(A, "{0}"));
		Type(A, "qqql");
		TestTrue("The next one", Shows(A, "Tablones de mensajes") && Shows(A, "Las pantallas ya están en español."));
	}
	{
		bbs::Session A(T.Store, Host, Alex, Device);
		TestTrue("Is kept", Shows(A, "Tablones de mensajes"));
		Type(A, "ll");
		TestTrue("English after the last", Shows(A, "Message boards") && Shows(A, "Language: English"));
	}
	TestTrue("English is kept too", Shows(bbs::Session(T.Store, Host, Alex, Device), "Message boards"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBbsZoneTest, "HeyoteBBS.TimeZone", Flags)
bool FBbsZoneTest::RunTest(const FString&)
{
	FTestBoard T;
	if (!TestTrue("Opens", T.Open()))
	{
		return false;
	}
	const bbs::User Sam{T.Store.Login(TEXT("s"), TEXT("Sam"), bbs::level::Moderator), "Sam"};
	const bbs::User Alex{T.Store.Login(TEXT("a"), TEXT("Alex")), "Alex"};
	const bbs::Device Device{"Terminal"};
	// Thursday 17 December 2026, 18:30 UTC.
	const int64 Now = FDateTime(2026, 12, 17, 18, 30).ToUnixTimestamp();
	bbs::Host Host = MakeHost();
	Host.Now = [Now] { return static_cast<int64_t>(Now); };
	Host.FormatTime = [](int64_t Time) { return std::string(TCHAR_TO_UTF8(*FDateTime::FromUnixTimestamp(Time).ToString(TEXT("%Y-%m-%d %H:%M")))); };

	bbs::Session S(T.Store, Host, Sam, Device);
	Type(S, "cz");
	TestTrue("Asks", Shows(S, "Time zone: UTC") && Shows(S, "In UTC it is now 2026-12-17 18:30"));
	Type(S, "noon\n");
	TestTrue("Not one", Shows(S, "That isn't a time zone"));
	S.Key(bbs::key::Escape);
	Type(S, "z-6\n");
	TestTrue("Chosen", Shows(S, "Times are in UTC-6 now") && T.Store.TimeZone(Sam.Id) == -360);
	// 20:00 for Sam is 02:00 the next day in UTC.
	Type(S, "aRaid\n");
	TestTrue("Their own clock", Shows(S, "When, in UTC-6?") && Shows(S, "It is now 2026-12-17 12:30"));
	Type(S, "20:00\n");
	TestTrue("Says when", Shows(S, "2026-12-17 20:00 UTC-6, in 7 h 30 min"));
	Type(S, "\n");
	const std::vector<bbs::Event> Events = T.Store.Events(Sam.Id, {bbs::kMainSystem});
	TestTrue("Kept in UTC", Events.size() == 1 && Events[0].StartsAt == FDateTime(2026, 12, 18, 2, 0).ToUnixTimestamp());
	TestTrue("Shown their way", Shows(S, "2026-12-17 20:00"));

	// Whoever is new is asked first, and may say no.
	bbs::Host Asks = Host;
	Asks.AskZone = true;
	const bbs::User Newt{T.Store.Login(TEXT("n"), TEXT("Newt")), "Newt"};
	{
		bbs::Session N(T.Store, Asks, Newt, Device);
		TestTrue("Asked first", Shows(N, "Your time zone") && Shows(N, "Esc:No, use UTC"));
		Type(N, "x\n");
		TestTrue("Must be one", Shows(N, "That isn't a time zone") && Shows(N, "Your time zone"));
	}
	{
		bbs::Session N(T.Store, Asks, Newt, Device);
		TestTrue("Again if they left", Shows(N, "Your time zone"));
		N.Key(bbs::key::Escape);
		TestTrue("No is an answer", Shows(N, "Times stay in UTC") && Shows(N, "Message boards") && T.Store.TimeZone(Newt.Id) == 0);
	}
	TestTrue("Not asked again", Shows(bbs::Session(T.Store, Asks, Newt, Device), "Message boards"));
	TestTrue("Nor who chose before", Shows(bbs::Session(T.Store, Asks, Sam, Device), "Message boards"));
	{
		bbs::Session N(T.Store, Asks, Alex, Device);
		Type(N, "+1\n");
		TestTrue("An answer goes on", Shows(N, "Times are in UTC+1 now") && Shows(N, "Message boards"));
		T.Store.SetTimeZone(Alex.Id, 0);
	}

	bbs::Session A(T.Store, Host, Alex, Device);
	Type(A, "c");
	TestTrue("UTC for who never said", Shows(A, "2026-12-18 02:00") && Shows(A, "in 7 h 30"));
	Type(A, "z+5:30\n\n");
	TestTrue("Another zone", Shows(A, "2026-12-18 07:30 UTC+5:30, in 7 h 30 min"));
	Type(A, "qzutc\n");
	TestTrue("Back to UTC", Shows(A, "Times are in UTC now") && Shows(A, "2026-12-18 02:00"));
	TestTrue("Is kept", Shows(bbs::Session(T.Store, Host, Sam, Device), "Message boards") && T.Store.TimeZone(Sam.Id) == -360 && T.Store.TimeZone(Alex.Id) == 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBbsKeepTest, "HeyoteBBS.Keep", Flags)
bool FBbsKeepTest::RunTest(const FString&)
{
	FTestBoard T;
	if (!TestTrue("Opens", T.Open(3, 3)))
	{
		return false;
	}
	const bbs::User Alex{T.Store.Login(TEXT("a"), TEXT("Alex")), "Alex"};
	const bbs::User Blake{T.Store.Login(TEXT("b"), TEXT("Blake")), "Blake"};
	const int64 General = T.Store.Boards(Alex.Id)[0].Id;
	const auto Subjects = [](const std::vector<bbs::Message>& List) {
		FString Out;
		for (const bbs::Message& M : List)
		{
			Out += UTF8_TO_TCHAR(M.Subject.c_str());
		}
		return Out;
	};
	const auto Post = [&](const char* Subject) { T.Store.Post(Alex.Id, General, Subject, "Text"); };
	const auto Mail = [&](const char* Subject) { T.Store.SendMail(Alex.Id, Blake.Id, Subject, "Text"); };

	Post("1"), Post("2"), Post("3");
	const auto First = T.Store.Messages(Alex.Id, General);
	T.Store.SetPinned(First[2].Id, true);
	TestEqual("Pinned is on top", Subjects(T.Store.Messages(Alex.Id, General)), FString(TEXT("132")));
	Post("4"), Post("5");
	TestEqual("Pinned doesn't age out", Subjects(T.Store.Messages(Alex.Id, General)), FString(TEXT("154")));
	for (const bbs::Message& M : T.Store.Messages(Alex.Id, General))
	{
		T.Store.SetPinned(M.Id, true);
	}
	Post("6");
	TestEqual("Unless there is nothing else", Subjects(T.Store.Messages(Alex.Id, General)), FString(TEXT("546")));
	Post("7");
	TestEqual("Then the rest are safe again", Subjects(T.Store.Messages(Alex.Id, General)), FString(TEXT("547")));

	Mail("1"), Mail("2"), Mail("3");
	const int64 Oldest = T.Store.Mail(Blake.Id)[2].Id;
	T.Store.SetSaved(Alex.Id, Oldest, true);
	TestFalse("Only its reader can save it", T.Store.Mail(Blake.Id)[2].Kept);
	T.Store.SetSaved(Blake.Id, Oldest, true);
	Mail("4"), Mail("5");
	TestEqual("Saved mail doesn't age out", Subjects(T.Store.Mail(Blake.Id)), FString(TEXT("541")));
	for (const bbs::Message& M : T.Store.Mail(Blake.Id))
	{
		T.Store.SetSaved(Blake.Id, M.Id, true);
	}
	Mail("6"), Mail("7"), Mail("8");
	TestEqual("A flood of mail costs one saved message at most", Subjects(T.Store.Mail(Blake.Id)), FString(TEXT("854")));

	// On the screen.
	const bbs::Device Terminal{"Terminal"};
	bbs::Session Player(T.Store, MakeHost(), Alex, Terminal);
	Type(Player, "b\n\nk");
	TestTrue("Players can't pin, even their own", Shows(Player, "Only moderators can pin") && !Shows(Player, "K:Pin"));
	const bbs::User Boss{T.Store.Login(TEXT("boss"), TEXT("Boss"), bbs::level::Moderator), "Boss"};
	bbs::Session Moderator(T.Store, MakeHost(), Boss, Terminal);
	Type(Moderator, "b\n");
	Moderator.Key(bbs::key::End);
	Type(Moderator, "\nk");
	TestTrue("Moderators can", Shows(Moderator, "Pinned to the top") && T.Store.Messages(Alex.Id, General)[0].Subject == "7");
	Type(Moderator, "k");
	TestTrue("And undo it", Shows(Moderator, "No longer pinned"));
	bbs::Session Reader(T.Store, MakeHost(), Blake, Terminal);
	Type(Reader, "m\nk");
	TestTrue("Anyone can save their mail", Shows(Reader, "Saved.") && T.Store.Mail(Blake.Id)[0].Kept);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBbsConfigTest, "HeyoteBBS.Config", Flags)
bool FBbsConfigTest::RunTest(const FString&)
{
	const FString File = FPaths::ProjectSavedDir() / TEXT("HeyoteBBSTest") / TEXT("Limits.ini");
	IFileManager::Get().Delete(*File);
	UBbsSettings* Settings = NewObject<UBbsSettings>();
	Settings->MaxMailPerPlayer = 77;
	Settings->SecondsBetweenMessages = 10.f;
	const auto Read = [&File] {
		FString Text;
		FFileHelper::LoadFileToString(Text, *File);
		return Text;
	};
	TestEqual("All are written to a new file", Settings->WriteMissingLimits(File), 17);
	TestTrue("With what they are", Read().Contains(TEXT("[/Script/HeyoteBBS.BbsSettings]")) && Read().Contains(TEXT("MaxMailPerPlayer=77")) && Read().Contains(TEXT("MaxReportsPerHour=10")) && Read().Contains(FString(TEXT("SecondsBetweenMessages=10")) + LINE_TERMINATOR));
	const FString Before = Read();
	TestEqual("Not twice", Settings->WriteMissingLimits(File), 0);
	TestEqual("Nothing changed", Read(), Before);

	const FString Mine = TEXT("; Mine\n[/Script/HeyoteBBS.BbsSettings]\nSystemName=Caf\u00e9\nmaxmailperplayer = 5\n;MaxMessageLength=1\n\n[Other]\nMaxMessagesPerBoard=3\n");
	FFileHelper::SaveStringToFile(Mine, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	TestEqual("Only what is missing", Settings->WriteMissingLimits(File), 16);
	const FString After = Read();
	TestTrue("What was there stays", After.StartsWith(TEXT("; Mine\n[/Script/HeyoteBBS.BbsSettings]\nSystemName=Caf\u00e9\nmaxmailperplayer = 5\n;MaxMessageLength=1\n; ")) && After.EndsWith(TEXT("\n\n[Other]\nMaxMessagesPerBoard=3\n")));
	// As Unreal reads it.
	FConfigFile Config;
	Config.Read(File);
	int32 Number = 0;
	TestTrue("Unreal reads them", Config.GetInt(TEXT("/Script/HeyoteBBS.BbsSettings"), TEXT("MaxMessagesPerBoard"), Number) && Number == Settings->MaxMessagesPerBoard);
	TestTrue("And what was there", Config.GetInt(TEXT("/Script/HeyoteBBS.BbsSettings"), TEXT("MaxMailPerPlayer"), Number) && Number == 5);

	Settings->MaxMessageLength = -1;
	Settings->MaxMessagesPerBoard = 0;
	Settings->MaxVisitorShare = 900;
	Settings->SecondsBetweenMessages = -5.f;
	Settings->PostReloadConfig(nullptr);
	TestTrue("Nothing that can't work", Settings->MaxMessageLength == 100 && Settings->MaxMessagesPerBoard == 1 && Settings->MaxVisitorShare == 100 && Settings->SecondsBetweenMessages == 0.f);
	IFileManager::Get().Delete(*File);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBbsLimitsTest, "HeyoteBBS.Limits", Flags)
bool FBbsLimitsTest::RunTest(const FString&)
{
	FTestBoard T;
	// 8 to a board, 10 to a group, 20 on the server, and 25% of a group's boards for visitors. 5 mails.
	if (!TestTrue("Opens", T.Open(FBbsLimits{8, 5, 10, 20, 25})))
	{
		return false;
	}
	const int64 Wolf = T.Store.Login(TEXT("a"), TEXT("Wolf"));
	const int64 Fox = T.Store.Login(TEXT("b"), TEXT("Fox"));
	const int64 Loner = T.Store.Login(TEXT("c"), TEXT("Loner"));
	const int64 General = T.Store.Boards(Wolf)[0].Id;
	const auto CountBy = [&](int64 BoardId, int64 Author) {
		int32 Out = 0;
		for (const bbs::Message& M : T.Store.Messages(Wolf, BoardId))
		{
			Out += M.AuthorId == Author;
		}
		return Out;
	};
	const auto Post = [&](int64 Who, int64 BoardId, const char* Key, int32 Times) {
		for (int32 i = 0; i < Times; ++i)
		{
			TestTrue("Posts", T.Store.Post(Who, BoardId, "Hi", "Text", Key));
		}
	};

	// The server's own board.
	Post(Fox, General, "f", 2);
	Post(Loner, General, "", 1);
	Post(Wolf, General, "w", 50);
	TestEqual("A flood doesn't push out the Foxes", CountBy(General, Fox), 2);
	TestEqual("Or someone with no group", CountBy(General, Loner), 1);
	TestEqual("But can use what is free", CountBy(General, Wolf), 5);
	Post(Fox, General, "f", 3);
	TestTrue("Until others need it", CountBy(General, Fox) == 3 && CountBy(General, Wolf) == 4);
	TestTrue("Posts are counted, even those that were dropped", T.Store.RecentPosts(Wolf, "w") == 50 && T.Store.RecentPosts(Fox, "f") == 5);

	for (const TCHAR* Alt : {TEXT("d"), TEXT("e"), TEXT("g"), TEXT("h")})
	{
		Post(T.Store.Login(Alt, Alt), General, "", 20);
	}
	TestEqual("Nor can many accounts", CountBy(General, Loner), 1);

	// A group's own boards.
	const int64 Wolves = T.Store.CreateSystem("w", "Wolves");
	const int64 Den = T.Store.AddBoard(Wolves, "Den");
	const int64 Hunt = T.Store.AddBoard(Wolves, "Hunt");
	Post(Wolf, Den, "w", 6);
	Post(Fox, Den, "f", 20);
	TestEqual("Visitors can't push out the hosts", CountBy(Den, Wolf), 6);
	TestEqual("Hosts aren't counted at home", T.Store.RecentPosts(Wolf, "w"), 50);
	Post(Wolf, Hunt, "w", 8);
	TestEqual("All of a group's boards share a limit", T.Store.Boards(Wolf, Wolves)[0].Messages + T.Store.Boards(Wolf, Wolves)[1].Messages, 10);

	Post(Fox, Den, "f", 20);
	TestEqual("Flooding one doesn't clear another", CountBy(Hunt, Wolf), 8);

	// The whole server: 8 on General and 10 of the Wolves', so 2 more fit.
	const int64 Foxes = T.Store.CreateSystem("f", "Foxes");
	const int64 Earth = T.Store.AddBoard(Foxes, "Earth");
	Post(Fox, Earth, "f", 4);
	TestEqual("The biggest group makes room", T.Store.Boards(Wolf, Wolves)[0].Messages + T.Store.Boards(Wolf, Wolves)[1].Messages, 8);
	TestTrue("Others don't", CountBy(Earth, Fox) == 4 && T.Store.Messages(Wolf, General).size() == 8);

	// Mailboxes.
	T.Store.SendMail(Fox, Loner, "Keep", "Text");
	for (int32 i = 0; i < 20; ++i)
	{
		T.Store.SendMail(Wolf, Loner, "Spam", "Text");
	}
	const auto Inbox = T.Store.Mail(Loner);
	TestTrue("A flood of mail doesn't push out the rest", Inbox.size() == 5 && Inbox.back().AuthorId == Fox);

	// The hourly limit, on the screen.
	bbs::Host Host = MakeHost();
	Host.GroupSystems = true;
	Host.UserGroup = bbs::Group{"w", "Wolves", true};
	bbs::Session Busy(T.Store, Host, bbs::User{Wolf, "Wolf"}, bbs::Device{"Terminal"});
	Type(Busy, "b\npAgain\nAnd again");
	Busy.Key(bbs::key::Send);
	TestTrue("Too many", Shows(Busy, "The Wolves have posted a lot"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBbsRightsTest, "HeyoteBBS.Rights", Flags)
bool FBbsRightsTest::RunTest(const FString&)
{
	FTestBoard T;
	if (!TestTrue("Opens", T.Open()))
	{
		return false;
	}
	const auto Player = [&T](const TCHAR* Name) { return bbs::User{T.Store.Login(Name, Name), TCHAR_TO_UTF8(Name)}; };
	const bbs::User Alex = Player(TEXT("Alex"));
	const bbs::User Blake = Player(TEXT("Blake"));
	const bbs::User Casey = Player(TEXT("Casey"));
	const bbs::User Fox = Player(TEXT("Fox"));
	const auto LogOn = [&T](const bbs::User& Who, const char* Key, const char* Name, bool bLeader, const char* Home = "") {
		bbs::Host Host = MakeHost();
		Host.GroupSystems = true;
		Host.UserGroup = bbs::Group{Key, Name, bLeader};
		bbs::Device Device{"Terminal"};
		Device.HomeGroup = Home;
		return MakeUnique<bbs::Session>(T.Store, Host, Who, Device);
	};
	// Opens the screen for one member's rights, and changes the one on this line.
	const auto Change = [](bbs::Session& S, int32 MemberLine, int32 RightLine) {
		for (int32 i = 0; i < 6 && !Shows(S, "Private mail"); ++i) { S.Key(U'q'); }
		S.Key(U'r');
		for (int32 i = 0; i < 4; ++i) { S.Key(bbs::key::Down); }
		Type(S, "\n");
		for (int32 i = 0; i < MemberLine; ++i) { S.Key(bbs::key::Down); }
		Type(S, "\n");
		for (int32 i = 0; i < RightLine; ++i) { S.Key(bbs::key::Down); }
		Type(S, "\n");
	};

	auto Leader = LogOn(Alex, "w", "Wolves", true);
	Type(*Leader, "r\n\n");
	const int64 Wolves = T.Store.SystemOfGroup("w")->Id;
	const int64 Den = T.Store.Boards(Alex.Id, Wolves)[0].Id;
	T.Store.Post(Alex.Id, Den, "Plans", "Text", "w");
	auto Member = LogOn(Blake, "w", "Wolves", false, "w");
	auto Other = LogOn(Casey, "w", "Wolves", false, "w");
	TestFalse("A member has none at first", Shows(*Member, "Run the"));
	Type(*Member, "b\n\nk");
	TestTrue("So can't pin", Shows(*Member, "Only moderators can pin"));

	// The leader is first in the list, then the rest by name.
	Change(*Leader, 1, 0);
	TestTrue("Given", Shows(*Leader, "Given.") && T.Store.Rights(Wolves, Blake.Id) == bbs::right::Moderate);
	Type(*Member, "k");
	TestTrue("It works at once", Shows(*Member, "Pinned"));
	Type(*Member, "qqqr");
	TestFalse("But only that", Shows(*Member, "Run the"));
	Change(*Leader, 0, 0);
	TestTrue("The leader can't lose any", Shows(*Leader, "You lead"));

	// The menu of a member who is waiting shows it, and the highlight stays where it was.
	Other->Key(bbs::key::End);
	T.Store.SetRights(Wolves, Casey.Id, bbs::right::Boards);
	Other->Refresh();
	TestTrue("The menu keeps up", Shows(*Other, "Run the Wolves"));
	T.Store.SetRights(Wolves, Casey.Id, 0);
	Other->Refresh();
	TestFalse("Both ways", Shows(*Other, "Run the"));
	Other->Key(bbs::key::Enter);
	TestTrue("The highlight stays on log off", Other->Closed());
	Other = LogOn(Casey, "w", "Wolves", false, "w");

	// Someone who may give rights.
	Change(*Leader, 1, 4);
	Change(*Member, 2, 0);
	TestEqual("Passes on what they have", T.Store.Rights(Wolves, Casey.Id), bbs::right::Moderate);
	Change(*Member, 2, 2);
	TestTrue("Not what they don't", Shows(*Member, "only give rights that you have") && T.Store.Rights(Wolves, Casey.Id) == bbs::right::Moderate);
	Change(*Member, 2, 4);
	TestTrue("Or the right to give rights", Shows(*Member, "Only the leader"));
	Change(*Member, 1, 2);
	TestTrue("Or to themselves", Shows(*Member, "your own rights"));
	Change(*Member, 0, 0);
	TestTrue("Or change the leader", Shows(*Member, "Only the leader"));
	Change(*Leader, 2, 4);
	Change(*Member, 2, 0);
	TestTrue("Or another who can", Shows(*Member, "Only the leader") && (T.Store.Rights(Wolves, Casey.Id) & bbs::right::Moderate));
	Type(*Member, "qqqr\n");
	TestTrue("Or change the settings", Shows(*Member, "don't have the right"));
	Type(*Member, "\x1b");
	Type(*Member, "r");
	Member->Key(bbs::key::End);
	Type(*Member, "dd");
	TestEqual("Or delete a board", static_cast<int32>(T.Store.Boards(Alex.Id, Wolves).size()), 1);

	// Taken away while they are using it.
	Change(*Other, 1, 0);
	TestEqual("Casey can't change Blake", T.Store.Rights(Wolves, Blake.Id), bbs::right::Moderate | bbs::right::Members);
	Type(*Other, "qqqr");
	for (int32 i = 0; i < 4; ++i) { Other->Key(bbs::key::Down); }
	Type(*Other, "\n\n");
	T.Store.SetRights(Wolves, Casey.Id, 0);
	Type(*Other, "\n");
	TestTrue("Gone at once", Shows(*Other, "don't have the right"));

	// The color of its terminals, for those who may change the settings.
	TestEqual("Not the server's color", T.Store.GetSystem(Wolves)->Color, 1);
	TestNotEqual("Two that differ", T.Store.GetSystem(Wolves)->Color2, 1);
	TSet<TPair<int32, int32>> Pairs;
	for (int32 i = 2; i < 32; ++i) { Pairs.Add({bbs::StartColor(i), bbs::StartColor2(i)}); }
	bool bAllTwo = Pairs.Num() == 30;
	for (const auto& Pair : Pairs) { bAllTwo &= Pair.Key != Pair.Value && Pair.Key >= 1 && Pair.Key <= 6 && Pair.Value >= 1 && Pair.Value <= 6; }
	TestTrue("The first 30 differ", bAllTwo);
	const uint32 Before = T.Store.GetSystemsVersion();
	auto Painter = LogOn(Alex, "w", "Wolves", true);
	const auto Paint = [](bbs::Session& S) {
		S.Key(U'r');
		S.Key(bbs::key::Home);
		for (int32 i = 0; i < 5; ++i) { S.Key(bbs::key::Down); }
		S.Key(bbs::key::Enter);
		S.Key(bbs::key::Enter);
	};
	Paint(*Painter);
	TestTrue("Next color", Shows(*Painter, "Green") && T.Store.GetSystem(Wolves)->Color == 2 && T.Store.GetSystemsVersion() != Before);
	for (int32 i = 0; i < 5; ++i) { Painter->Key(bbs::key::Enter); }
	TestEqual("Around to the first", T.Store.GetSystem(Wolves)->Color, 0);
	Painter->Key(bbs::key::Down);
	const int32 Trim = T.Store.GetSystem(Wolves)->Color2;
	TSet<int32> Trims;
	for (int32 i = 0; i < 8; ++i) { Painter->Key(bbs::key::Enter); Trims.Add(T.Store.GetSystem(Wolves)->Color2); }
	TestTrue("Every color, and none", Trims.Num() == 8 && Trims.Contains(-1) && T.Store.GetSystem(Wolves)->Color2 == Trim);
	Painter->Key(bbs::key::Down);
	Type(*Painter, "\n|12Keep out\nor else");
	Painter->Key(bbs::key::Preview);
	TestTrue("Preview as on the terminal", Shows(*Painter, "Keep out") && Shows(*Painter, "READY"));
	Painter->Key(bbs::key::Escape);
	Painter->Key(bbs::key::Send);
	TestTrue("Idle text", Shows(*Painter, "Saved.") && T.Store.GetSystem(Wolves)->Idle == "|12Keep out\nor else");
	const bbs::Screen Small = bbs::DrawIdle("|12Keep out\nor else", "Gate", true);
	TestTrue("In the middle", Small.Columns() == 40 && Small.RowText(5) == std::string(16, ' ') + "Keep out" && Small.At(16, 5).Attr == 12 && Small.RowText(13).find("Gate") == 1 && Small.RowText(13).find("IN USE") != std::string::npos);
	TestEqual("Larger if it has to be", bbs::DrawIdle(std::string(60, 'x'), "", false).Columns(), 80);
	// It starts with what is there. Emptying it brings the names back.
	Painter->Key(bbs::key::Enter);
	TestTrue("Edits what is there", Shows(*Painter, "or else"));
	Painter->Key(bbs::key::SelectAll);
	Painter->Key(bbs::key::Delete);
	Painter->Key(bbs::key::Send);
	TestTrue("Names again", T.Store.GetSystem(Wolves)->Idle.empty() && Shows(*Painter, "names again"));
	// The right is taken away while they write.
	T.Store.SetRights(Wolves, Casey.Id, bbs::right::Settings);
	auto Writer = LogOn(Casey, "w", "Wolves", false);
	Paint(*Writer);
	Writer->Key(bbs::key::End);
	Type(*Writer, "\nMine now");
	T.Store.SetRights(Wolves, Casey.Id, 0);
	Writer->Key(bbs::key::Send);
	TestTrue("Not after the right is gone", T.Store.GetSystem(Wolves)->Idle.empty() && Shows(*Writer, "don't have the right"));
	T.Store.SetColors(Wolves, 0, Trim);
	// Moderators have the server's own terminals, and any other's if it has to be cleaned up.
	const bbs::User Boss = Player(TEXT("Boss"));
	TestFalse("Not for others", Shows(*LogOn(Alex, "w", "Wolves", true), "Look of the terminals"));
	T.Store.SetLevel(Boss.Id, bbs::level::Moderator);
	auto Admin = LogOn(Boss, "", "", false);
	Type(*Admin, "e\n");
	TestEqual("The server's color", T.Store.GetSystem(1)->Color, 1);
	Admin->Key(bbs::key::End);
	Type(*Admin, "\nWelcome aboard");
	Admin->Key(bbs::key::Send);
	TestTrue("The server's text", T.Store.GetSystem(1)->Idle == "Welcome aboard");
	T.Store.SetRights(Wolves, Casey.Id, bbs::right::Boards);
	auto NoPainter = LogOn(Casey, "w", "Wolves", false);
	Paint(*NoPainter);
	TestEqual("Not without the right", T.Store.GetSystem(Wolves)->Color, 0);
	T.Store.SetRights(Wolves, Casey.Id, 0);

	// What a terminal of the tribe says to each.
	TestTrue("Connects", Shows(*LogOn(Alex, "w", "Wolves", true, "w"), "CONNECT - Wolves @"));
	auto Refused = LogOn(Fox, "f", "Foxes", true, "w");
	TestTrue("Says why not", Shows(*Refused, "CONNECT - Test") && Shows(*Refused, "Wolves is for members only"));
	TestTrue("How to start one", Shows(*LogOn(Fox, "f", "Foxes", true, "f"), "Press R to start one"));

	// From the list of boards.
	auto AtHome = LogOn(Alex, "w", "Wolves", true, "w");
	Type(*AtHome, "b");
	TestTrue("A hint to add a board", Shows(*AtHome, "A:Add a board"));
	Type(*AtHome, "aHunts\n");
	TestTrue("Added", Shows(*AtHome, "Added.") && T.Store.Boards(Alex.Id, Wolves).size() == 2);
	T.Store.DeleteBoard(T.Store.Boards(Alex.Id, Wolves)[1].Id);
	auto Public = LogOn(Alex, "w", "Wolves", true);
	Type(*Public, "ba");
	TestTrue("Not to the server's own", Shows(*Public, "server's owner") && !Shows(*Public, "A:Add"));
	Type(*Public, "\n");
	TestTrue("How to start", Shows(*Public, "Press P to start") && Shows(*Public, "P:Post a message"));

	// Another tribe's leader, and their members, have no say, even on a board that both carry.
	T.Store.UpdateSystem(Wolves, "Wolves", bbs::Visitors::Post);
	T.Store.UpdateBoard(Den, true, true);
	auto Rival = LogOn(Fox, "f", "Foxes", true);
	Type(*Rival, "r\n\n");
	const int64 Foxes = T.Store.SystemOfGroup("f")->Id;
	T.Store.SetCarried(Foxes, Den, true);
	Type(*Rival, "qn");
	Rival->Key(bbs::key::Down);
	Type(*Rival, "\nb\n\nk");
	TestTrue("A rival leader can't pin", Shows(*Rival, "Wolves @") && Shows(*Rival, "Only moderators can pin"));
	Type(*Rival, "dd");
	TestEqual("Or delete", T.Store.Boards(Alex.Id, Wolves)[0].Messages, 1);
	Type(*Rival, "qp");
	TestTrue("Or announce", Shows(*Rival, "Only moderators can post"));
	auto Home = LogOn(Fox, "f", "Foxes", true, "f");
	Type(*Home, "b");
	Home->Key(bbs::key::Down);
	Type(*Home, "\n\ndd");
	TestTrue("Nor from home", Shows(*Home, "Plans") && T.Store.Boards(Alex.Id, Wolves)[0].Messages == 1);
	T.Store.SetRights(Wolves, Fox.Id, bbs::right::All);
	TestEqual("Nor be given rights", T.Store.Rights(Wolves, Fox.Id), 0);

	// Leaving ends them, even for someone who comes back.
	LogOn(Blake, "f", "Foxes", false);
	LogOn(Blake, "w", "Wolves", false);
	TestEqual("Leaving ends them", T.Store.Rights(Wolves, Blake.Id), 0);
	// The lead passes to someone else.
	LogOn(Alex, "w", "Wolves", false);
	auto Next = LogOn(Casey, "w", "Wolves", true);
	TestTrue("A new leader has every right", Shows(*Next, "Run the Wolves"));
	auto Former = LogOn(Alex, "w", "Wolves", false);
	TestFalse("The last one has none", Shows(*Former, "Run the"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBbsEditorTest, "HeyoteBBS.Editor", Flags)
bool FBbsEditorTest::RunTest(const FString&)
{
	FTestBoard T;
	if (!TestTrue("Opens", T.Open()))
	{
		return false;
	}
	const bbs::User Alex{T.Store.Login(TEXT("a"), TEXT("Alex")), "Alex"};
	bbs::Host Host = MakeHost();
	Host.MaxBody = 1000;
	Host.Filter = [](const std::string& Text) { return Text.find("darn") == std::string::npos ? Text : std::string("****"); };
	bbs::Session S(T.Store, Host, Alex, bbs::Device{"Terminal"});
	// What is written so far, by copying all of it.
	const auto Text = [&S] {
		S.Key(bbs::key::Ctrl('k'));
		S.Key(U'h');
		S.Key(bbs::key::Copy);
		return FString(UTF8_TO_TCHAR(S.TakeCopied().c_str()));
	};
	// ^ and a letter is Ctrl.
	const auto Keys = [&S](const char* List) {
		for (; *List; ++List)
		{
			if (*List == '^') { S.Key(bbs::key::Ctrl(*++List)); }
			else { S.Key(static_cast<char32_t>(*List)); }
		}
	};
	const auto Clear = [&S] { S.Key(bbs::key::SelectAll); S.Key(bbs::key::Delete); };

	S.Paste("qqq\nb");
	TestTrue("Pasting is never a command", !S.Closed() && Shows(S, "Private mail") && Shows(S, "Start a message first"));
	Type(S, "b\np");
	S.Paste("\n  A subject\r\nnot this");
	TestTrue("One line in a field", Shows(S, "A subject") && !Shows(S, "not this"));
	Type(S, "\n");

	// WordStar.
	Type(S, "one two three\nfour");
	Keys("^qr^f^t");
	TestEqual("Word right, delete word", Text(), FString(TEXT("one three\nfour")));
	Keys("^u");
	TestEqual("Undo", Text(), FString(TEXT("one two three\nfour")));
	Keys("^qr^kb^f^k^k^qc^kc");
	TestEqual("Copy a block", Text(), FString(TEXT("one two three\nfourone ")));
	Keys("^u^qr^kb^f^kk^qc^kv");
	TestEqual("Move a block", Text(), FString(TEXT("two three\nfourone ")));
	Keys("^qr^x^y");
	TestEqual("Delete a line", Text(), FString(TEXT("two three\n")));
	Keys("^qr^d^d^d^qy");
	TestEqual("Delete to the end", Text(), FString(TEXT("two\n")));
	Keys("^qr^vT^v^aa^g");
	TestEqual("Type over, then insert", Text(), FString(TEXT("awo\n")));
	Keys("^k");
	TestTrue("Shows a command that isn't finished", Shows(S, "^K"));
	S.Key(bbs::key::Escape);
	TestTrue("Esc ends only that", Shows(S, "awo") && !Shows(S, "throw this away"));
	S.Key(bbs::key::Help);
	TestTrue("Keys", Shows(S, "Keys for writing"));
	S.Key(bbs::key::Escape);

	// Shift and the arrows.
	Clear();
	Type(S, "hello world");
	for (int32 i = 0; i < 5; ++i) { S.Key(bbs::key::Anchor); S.Key(bbs::key::Left); }
	S.Key(bbs::key::Copy);
	TestEqual("Copies what is selected", FString(UTF8_TO_TCHAR(S.TakeCopied().c_str())), FString(TEXT("world")));
	S.Paste("there");
	TestEqual("Pasting replaces it", Text(), FString(TEXT("hello there")));
	S.Key(bbs::key::Ctrl('u'));
	TestEqual("And can be undone", Text(), FString(TEXT("hello world")));
	S.Key(bbs::key::Cut);
	TestTrue("Nothing to cut", S.TakeCopied().empty() && Shows(S, "Select something"));
	Clear();
	S.Paste("a\r\nb\tc\x01\xE2\x80\xAE.");
	TestEqual("Control characters are left out", Text(), FString(TEXT("a\nb    c.")));
	Clear();
	S.Paste("\x1b[0mpart of a picture", true);
	TestTrue("A picture without its end is no use", Shows(S, "too large to paste") && Text().IsEmpty());
	S.Paste("short", true);
	TestTrue("A text without its end says so", Shows(S, "part of it") && Text() == TEXT("short"));
	S.Key(bbs::key::Escape);
	S.Paste(" again");
	S.Key(bbs::key::Escape);
	TestTrue("Esc asks again after pasting", Shows(S, "throw this away") && Text() == TEXT("short again"));
	Clear();
	S.Paste(std::string(1500, 'x'));
	TestTrue("Too long is cut, and says so", Text().Len() == 1000 && (S.Paste("y"), Shows(S, "part of it")));
	Type(S, "z");
	TestEqual("And stays so", Text().Len(), 1000);

	// Pictures. The same one as Unicode, as DOS bytes shown as Windows characters, and moved around.
	Clear();
	S.Paste("\x1b[2J\x1b[1;31m\xE2\x96\x88\xE2\x96\x88\x1b[0;44m \x1b[0m\r\nend");
	const FString Red = Text();
	TestEqual("ANSI becomes color codes", Red, FString(TEXT("|12\x2588\x2588|17 \n|07|16end")));
	Clear();
	S.Paste("\x1b[1;31m\xC3\x9B\xC3\x9B\x1b[0;44m \x1b[0m\r\nend");
	TestEqual("From a text editor", Text(), Red);
	Clear();
	S.Paste("\x1b[2;1Hend\x1b[1;1H\x1b[1;31m\xE2\x96\x88\xE2\x96\x88\x1b[0;44m ");
	TestEqual("Drawn in another order", Text(), Red);
	S.Key(bbs::key::Preview);
	TestTrue("Preview", Shows(S, "How it will look") && Shows(S, "\nend") && S.GetScreen().At(0, 4).Attr == 12 && S.GetScreen().At(2, 4).Attr == 0x1C);
	S.Key(bbs::key::Escape);
	std::string Big = "\x1b[0m";
	for (int32 i = 0; i < 600; ++i) { Big += i % 2 ? "\x1b[31mX" : "\x1b[32mX"; }
	S.Paste(Big);
	TestTrue("Half a picture is no use", Shows(S, "That picture takes") && Text() == Red);
	Keys("^qc\x1b");
	Keys("^p2");
	TestTrue("WWIV's color keys", Text().EndsWith(TEXT("end|14")));
	Type(S, "!");
	S.Key(bbs::key::Send);
	TestTrue("Posted", Shows(S, "Posted."));
	Type(S, "\n");
	TestTrue("Read in color", Shows(S, "\nend!") && S.GetScreen().At(0, 4).Attr == 12 && S.GetScreen().At(3, 5).Attr == 14);
	S.Key(bbs::key::Copy);
	TestEqual("Copied without the codes", FString(UTF8_TO_TCHAR(S.TakeCopied().c_str())), FString(TEXT("\x2588\x2588 \nend!")));

	// The filter isn't fooled by a code inside a word.
	Type(S, "qpBad\nda|12rn");
	S.Key(bbs::key::Ctrl('k'));
	S.Key(bbs::key::Ctrl('d'));
	Type(S, "\n");
	TestTrue("Filtered", Shows(S, "****") && !Shows(S, "rn"));

	// On a narrow screen a wide picture is cut, so what is left still lines up.
	Type(S, "qpWide\n");
	S.Paste("\x1b[0m" + [] { std::string Row; for (int32 i = 0; i < 60; ++i) { Row += "\xE2\x96\x88"; } return Row; }() + "\r\nsecond");
	S.Key(bbs::key::Send);
	bbs::Session Narrow(T.Store, Host, Alex, bbs::Device{"Tablet", 40, 16, {}, true});
	Type(Narrow, "b\n\n");
	TestTrue("Cut", Shows(Narrow, "Wide") && Narrow.GetScreen().RowText(5) == "second");
	// Leaving with ^KQ asks first, as Esc does.
	Type(S, "pGone\nx");
	Keys("^k^q");
	TestTrue("Asks", Shows(S, "throw this away"));
	Keys("^k^q");
	TestTrue("Leaves", Shows(S, "Cancelled."));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBbsKeysTest, "HeyoteBBS.Keys", Flags)
bool FBbsKeysTest::RunTest(const FString&)
{
	// Not the clipboard of whoever runs the tests.
	FString Clipboard = TEXT("from outside");
	TGuardValue<TFunction<void(const FString&)>> GuardSet(FBbsClipboard::Set, [&Clipboard](const FString& Text) { Clipboard = Text; });
	TGuardValue<TFunction<FString()>> GuardGet(FBbsClipboard::Get, [&Clipboard] { return Clipboard; });
	TArray<uint16> Sent;
	FString Pasted;
	const TSharedRef<FBbsScreenModel> Model = MakeShared<FBbsScreenModel>();
	Model->Reset(40, 12);
	Model->Put(0, 1, TEXT("First line"), 7);
	Model->Put(0, 2, TEXT("Second line"), 7);
	const TSharedRef<SBbsScreen> Screen = SNew(SBbsScreen).Model(Model)
		.OnKey(FOnBbsKey::CreateLambda([&Sent](uint16 Key) { Sent.Add(Key); }))
		.OnPaste(FOnBbsPaste::CreateLambda([&Pasted](const FString& Text) { Pasted = Text; }));
	const auto Press = [&](const FKey& Key, bool bCtrl, bool bShift = false) {
		Sent.Reset();
		const FModifierKeysState Held(bShift, false, bCtrl, false, false, false, false, false, false);
		Screen->OnKeyDown(FGeometry(), FKeyEvent(Key, Held, 0, false, 0, 0));
		return Sent;
	};
	const auto Is = [](char32_t Key) { return TArray<uint16>{static_cast<uint16>(Key)}; };
	Screen->bWordStar = false;
	TestTrue("Copy", Press(EKeys::C, true) == Is(bbs::key::Copy));
	TestTrue("Cut", Press(EKeys::X, true) == Is(bbs::key::Cut));
	TestTrue("Paste", Press(EKeys::V, true).IsEmpty() && Pasted == TEXT("from outside"));
	TestTrue("WordStar's others work too", Press(EKeys::Y, true) == Is(bbs::key::Ctrl('y')));
	Press(EKeys::K, true);
	TestTrue("^K^C is WordStar's", Press(EKeys::C, true) == Is(bbs::key::Ctrl('c')));
	TestTrue("Only the next key", Press(EKeys::C, true) == Is(bbs::key::Copy));
	TestTrue("Shift selects", Press(EKeys::Left, false, true) == TArray<uint16>{static_cast<uint16>(bbs::key::Anchor), static_cast<uint16>(bbs::key::Left)});
	TestTrue("By words", Press(EKeys::Right, true) == Is(bbs::key::Ctrl('f')));
	Screen->bWordStar = true;
	TestTrue("WordStar", Press(EKeys::C, true) == Is(bbs::key::Ctrl('c')) && Press(EKeys::X, true) == Is(bbs::key::Ctrl('x')));
	Pasted.Reset();
	TestTrue("Its paste", Press(EKeys::Insert, false, true).IsEmpty() && Pasted == TEXT("from outside"));
	TestTrue("Its copy", Press(EKeys::Insert, true) == Is(bbs::key::Copy));
	TestTrue("Its cut", Press(EKeys::Delete, false, true) == Is(bbs::key::Cut));
	TestEqual("Text from the screen", Model->GetText(FIntPoint(3, 2), FIntPoint(6, 1)), FString(TEXT("line")) + LINE_TERMINATOR + TEXT("Seco"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBbsBaudTest, "HeyoteBBS.Baud", Flags)
bool FBbsBaudTest::RunTest(const FString&)
{
	FBbsScreenModel Target;
	FBbsScreenModel Shown;
	Target.Reset(40, 3);
	Shown.Reset(40, 3);
	Target.Put(0, 0, TEXT("Hello there"), 7);
	Target.Put(5, 2, TEXT("Menu"), 7);
	float Budget = 7.f;
	TestFalse("Not all at once", Shown.TypeToward(Target, Budget));
	TestEqual("Spaces are free", Shown.ToString(), FString(TEXT("Hello th\n\n\n")));
	TestTrue("The cursor is where it got to", Shown.CursorX == 8 && Shown.CursorY == 0);
	Budget += 100.f;
	TestTrue("Done", Shown.TypeToward(Target, Budget));
	TestEqual("All of it", Shown.ToString(), Target.ToString());
	TestTrue("Idle time isn't saved", Budget <= 1.f);

	// A highlight moves at once.
	Budget = 0.f;
	Target.Put(5, 2, TEXT("Menu"), 0x30);
	TestTrue("Colors are free", Shown.TypeToward(Target, Budget) && Shown.Attrs == Target.Attrs);

	// Old text goes first, and an unchanged line stays.
	Target.Put(5, 2, TEXT("Post"), 7);
	TestFalse("New text", Shown.TypeToward(Target, Budget));
	TestEqual("Wiped", Shown.ToString(), FString(TEXT("Hello there\n\n\n")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBbsNetworkTest, "HeyoteBBS.Network", Flags)
bool FBbsNetworkTest::RunTest(const FString&)
{
	FTestBoard T;
	T.Boards[0].bShared = true;
	if (!TestTrue("Opens", T.Open()))
	{
		return false;
	}
	const bbs::User Alex{T.Store.Login(TEXT("a"), TEXT("Alex")), "Alex"};
	const bbs::User Blake{T.Store.Login(TEXT("b"), TEXT("Blake")), "Blake"};
	const auto Host = [](const char* Key, const char* Name, bool bLeader) {
		bbs::Host H = MakeHost();
		H.GroupSystems = true;
		H.UserGroup = bbs::Group{Key, Name, bLeader};
		return H;
	};
	const bbs::Device Terminal{"Terminal"};

	// Alex starts a board for the Wolves.
	bbs::Session A(T.Store, Host("w", "Wolves", true), Alex, Terminal);
	Type(A, "r\n\n");
	TestTrue("Started", Shows(A, "for members only") && Shows(A, "General"));
	const int64 Wolves = T.Store.SystemOfGroup("w")->Id;
	Type(A, "qn");
	A.Key(bbs::key::Down);
	Type(A, "\n");
	TestTrue("Connected", Shows(A, "CONNECT - Wolves @") && Shows(A, "Hang up"));
	Type(A, "b\npPlans\nAttack at dawn");
	A.Key(bbs::key::Send);
	TestTrue("Posted", Shows(A, "Posted."));
	TestEqual("Not on the server's own board", T.Store.Boards(Alex.Id)[0].Messages, 0);

	// Blake of the Foxes can't get in until visitors may.
	bbs::Session B(T.Store, Host("f", "Foxes", true), Blake, Terminal);
	Type(B, "n");
	B.Key(bbs::key::Down);
	Type(B, "\n");
	TestTrue("Kept out", Shows(B, "for members only") && !Shows(B, "Hang up"));
	bbs::Device WolfTerminal{"Terminal"};
	WolfTerminal.HomeGroup = "w";
	bbs::Session Thief(T.Store, Host("f", "Foxes", true), Blake, WolfTerminal);
	TestFalse("Nor by using their terminal", Shows(Thief, "Wolves @"));
	TestTrue("A name can be used once", T.Store.CreateSystem("x", "WOLVES") == 0);

	T.Store.UpdateSystem(Wolves, "Wolves", bbs::Visitors::Read);
	Type(B, "\nb\n\n");
	TestTrue("A visitor reads", Shows(B, "Attack at dawn"));
	Type(B, "d");
	TestTrue("But can't delete", Shows(B, "your own messages"));
	Type(B, "qp");
	TestTrue("Or post", Shows(B, "Visitors can only read"));
	T.Store.UpdateSystem(Wolves, "Wolves", bbs::Visitors::Post);
	Type(B, "pSpy\nHello");
	T.Store.UpdateSystem(Wolves, "Wolves", bbs::Visitors::None);
	B.Key(bbs::key::Send);
	TestTrue("Closing it disconnects them", Shows(B, "closed the connection"));
	TestEqual("And nothing was posted", T.Store.Boards(Alex.Id, Wolves)[0].Messages, 1);

	// The Wolves share a board, and the Foxes carry it.
	bbs::Session A2(T.Store, Host("w", "Wolves", true), Alex, WolfTerminal);
	TestTrue("Starts on its group's board", Shows(A2, "Wolves @"));
	Type(A2, "r");
	A2.Key(bbs::key::End);
	Type(A2, "s");
	TestTrue("Shared", Shows(A2, "can carry it now"));
	bbs::Session F(T.Store, Host("f", "Foxes", true), Blake, Terminal);
	Type(F, "r\n\n");
	F.Key(bbs::key::Down);
	F.Key(bbs::key::Down);
	F.Key(bbs::key::Down);
	Type(F, "\n");
	TestTrue("The server's shared board is on offer too", Shows(F, "from Test") && Shows(F, "from Wolves"));
	F.Key(bbs::key::Down);
	Type(F, "\n");
	TestTrue("Carried", Shows(F, "[x]"));
	const int64 Foxes = T.Store.SystemOfGroup("f")->Id;
	const auto FoxBoards = T.Store.Boards(Blake.Id, Foxes);
	TestEqual("On the Foxes' board", static_cast<int32>(FoxBoards.size()), 2);
	T.Store.Post(Blake.Id, FoxBoards[1].Id, "Reply", "From afar");
	TestEqual("A post reaches both", T.Store.Boards(Alex.Id, Wolves)[0].Messages, 2);

	// Only a leader runs a board.
	bbs::Session Member(T.Store, Host("w", "Wolves", false), Alex, Terminal);
	TestFalse("Members don't", Shows(Member, "Run the"));
	bbs::Session Alone(T.Store, Host("", "", true), Alex, Terminal);
	TestFalse("Nor players with no group", Shows(Alone, "Run the"));

	T.Store.UpdateBoard(FoxBoards[1].Id, false, false);
	TestEqual("No longer shared", static_cast<int32>(T.Store.Boards(Blake.Id, Foxes).size()), 1);
	TestFalse("The server's own can't be deleted", T.Store.DeleteSystem(bbs::kMainSystem));
	TestTrue("Deleted", T.Store.DeleteSystem(Wolves));
	TestEqual("With its boards", static_cast<int32>(T.Store.Boards(Alex.Id, Wolves).size()), 0);
	Type(A2, "q");
	TestTrue("Anyone on it is disconnected", Shows(A2, "closed the connection"));
	T.Store.Close();
	TestTrue("Opens again", T.Open());
	TestTrue("The Foxes are still there", T.Store.SystemOfGroup("f").has_value());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBbsStaffTest, "HeyoteBBS.Staff", Flags)
bool FBbsStaffTest::RunTest(const FString&)
{
	FTestBoard T;
	if (!TestTrue("Opens", T.Open()))
	{
		return false;
	}
	const auto Player = [&T](const TCHAR* Identity, const TCHAR* Name, int32 Level = 0) { return bbs::User{T.Store.Login(Identity, Name, Level), TCHAR_TO_UTF8(Name)}; };
	const bbs::User Boss = Player(TEXT("steam:1"), TEXT("Boss"), bbs::level::Sysop);
	const bbs::User Mod = Player(TEXT("steam:2"), TEXT("Mod"));
	const bbs::User Alex = Player(TEXT("steam:3|char:alex"), TEXT("Alex"));
	const bbs::User Troll = Player(TEXT("steam:4|char:troll"), TEXT("Troll"));
	const int64 General = T.Store.Boards(Alex.Id)[0].Id;
	int32 Reported = 0;
	const auto LogOn = [&](const bbs::User& Who, int32 Columns = 80, int32 Rows = 25) {
		bbs::Host Host = MakeHost();
		Host.GroupSystems = true;
		Host.UserGroup = bbs::Group{"t", "Trolls", Who.Id == Troll.Id};
		Host.Reported = [&Reported] { ++Reported; };
		return MakeUnique<bbs::Session>(T.Store, Host, Who, bbs::Device{"Terminal", Columns, Rows});
	};
	// To the main menu, then these keys.
	const auto From = [](bbs::Session& S, const char* Keys) {
		for (int32 i = 0; i < 8 && !Shows(S, "Log off"); ++i) { S.Key(U'q'); }
		Type(S, Keys);
	};
	// Opens a player's screen, and does what is on the line that has this text, if there is one.
	const auto Do = [&](bbs::Session& S, int64 Id, const char* Text) {
		From(S, "s");
		S.Key(bbs::key::Down);
		Type(S, ("\nf#" + std::to_string(Id) + "\n\n").c_str());
		for (int32 i = 0; i < 20; ++i)
		{
			S.Key(bbs::key::Enter);
			if (Shows(S, (std::string("Press Enter again: ") + Text).c_str()))
			{
				S.Key(bbs::key::Enter);
				return;
			}
			S.Key(bbs::key::Down);
		}
	};
	const auto Ban = [&T](const bbs::User& Who) { return T.Store.GetStanding(Who.Id).BannedUntil != 0; };

	// Who gets in.
	auto Sysop = LogOn(Boss);
	TestTrue("A sysop has the menu", Shows(*Sysop, "Sysop menu"));
	auto Plain = LogOn(Alex);
	Type(*Plain, "s");
	TestTrue("Others don't", Shows(*Plain, "Log off") && !Shows(*Plain, "Moderate") && !Shows(*Plain, "Sysop menu"));
	Do(*Sysop, Mod.Id, "Make a moderator");
	TestEqual("Makes a moderator", T.Store.GetStanding(Mod.Id).Level, bbs::level::Moderator);
	auto Moderator = LogOn(Mod);
	Type(*Moderator, "s");
	TestTrue("Who has less", Shows(*Moderator, "Reports") && !Shows(*Moderator, "The server's boards"));
	Moderator->Key(bbs::key::End);
	Type(*Moderator, "\n");
	TestTrue("The log", Shows(*Moderator, "Boss #1 Mod #2: Make a moderator"));

	// Nobody can act against their own level or above, or their own account.
	const bbs::User Second = Player(TEXT("steam:5"), TEXT("Second"), bbs::level::Moderator);
	const bbs::User BossAlt = Player(TEXT("steam:1|char:alt"), TEXT("Alt"));
	for (const int64 Id : {Boss.Id, Mod.Id, Second.Id, BossAlt.Id}) { Do(*Moderator, Id, "Ban for good"); }
	TestTrue("Not upwards or sideways", !Ban(Boss) && !Ban(Mod) && !Ban(Second) && !Ban(BossAlt));
	Moderator->Key(bbs::key::Enter);
	TestTrue("Says why", Shows(*Moderator, "Only for players below"));
	Do(*Moderator, Alex.Id, "Make a moderator");
	TestEqual("Moderators don't choose moderators", T.Store.GetStanding(Alex.Id).Level, 0);
	Do(*Sysop, Second.Id, "Make an ordinary player");
	TestEqual("What the settings say stays", T.Store.GetStanding(Second.Id).Level, bbs::level::Moderator);

	// Reports.
	T.Store.Post(Troll.Id, General, "Cheap gold", "Visit my site");
	From(*Plain, "b\n\n!");
	TestTrue("Asks first", Shows(*Plain, "Press ! again") && T.Store.ReportCount() == 0);
	Type(*Plain, "n!");
	TestEqual("A key between starts over", T.Store.ReportCount(), 0);
	Type(*Plain, "!");
	TestTrue("Reported", Shows(*Plain, "Thank you") && T.Store.ReportCount() == 1 && Reported == 1);
	Type(*Plain, "!!");
	TestTrue("Once each", Shows(*Plain, "already reported") && Reported == 1);
	auto Other = LogOn(Second);
	From(*Other, "b\n\n!!");
	TestTrue("The same one for two", T.Store.Reports().size() == 1 && T.Store.Reports()[0].Reporters == 2 && T.Store.Reports()[0].Reporter.Id == Alex.Id);
	auto Writer = LogOn(Troll);
	From(*Writer, "b\n\n!");
	TestTrue("Not your own", Shows(*Writer, "wrote this yourself"));
	Type(*Writer, "dd");
	TestTrue("The evidence stays", T.Store.Messages(Alex.Id, General).empty() && T.Store.Reports()[0].Body == "Visit my site");

	// A report about a moderator is for someone else, and doesn't tell them who sent it.
	T.Store.Post(Mod.Id, General, "Mine", "Moderator's text");
	From(*Plain, "b\n\n!!");
	From(*Moderator, "");
	TestTrue("Counted on the menu", Shows(*Moderator, "2 new"));
	Type(*Moderator, "s\n");
	Moderator->Key(bbs::key::End);
	Type(*Moderator, "\n");
	TestTrue("Doesn't say who", Shows(*Moderator, "Moderator's text") && !Shows(*Moderator, "Alex"));
	Type(*Moderator, "dd");
	TestTrue("Can't settle it", Shows(*Moderator, "Only a sysop") && T.Store.Messages(Alex.Id, General).size() == 1);
	Type(*Moderator, "l");
	TestEqual("Or leave it", T.Store.ReportCount(), 2);
	Type(*Moderator, "q");
	Moderator->Key(bbs::key::Home);
	Type(*Moderator, "\n");
	TestTrue("Says who", Shows(*Moderator, "Alex #3 and 1 more"));
	Type(*Moderator, "p");
	TestTrue("To the player", Shows(*Moderator, "Troll #4") && Shows(*Moderator, "Mute for an hour"));
	Type(*Moderator, "q");
	TestTrue("And back", Shows(*Moderator, "Visit my site"));
	Type(*Moderator, "l");
	TestEqual("Left", T.Store.ReportCount(), 1);
	// A moderator can't get at the others' posts from the board either.
	T.Store.Post(Boss.Id, General, "Rules", "Be nice");
	From(*Moderator, "b\n\ndd");
	TestTrue("Not a sysop's post", Shows(*Moderator, "Only for players below") && T.Store.Messages(Alex.Id, General).size() == 2);
	From(*Sysop, "s\n\ndd");
	TestTrue("A sysop settles the other", T.Store.ReportCount() == 0 && T.Store.Messages(Alex.Id, General).size() == 1);

	// Mail is shown to moderators only if its reader says so.
	T.Store.SendMail(Troll.Id, Alex.Id, "Hey", "Nasty words");
	From(*Plain, "m\n!");
	TestTrue("Says that they will read it", Shows(*Plain, "let moderators read it"));
	Type(*Plain, "!");
	TestTrue("Mail", T.Store.Reports().size() == 1 && T.Store.Reports()[0].Body == "Nasty words");

	// The look of a tribe's terminals.
	const int64 Trolls = T.Store.CreateSystem("t", "Rude name");
	T.Store.SetIdle(Trolls, "Rude text", Troll.Id);
	From(*Plain, "n");
	Plain->Key(bbs::key::End);
	Type(*Plain, "!!");
	TestTrue("Look", Shows(*Plain, "Thank you") && T.Store.Reports().size() == 2 && T.Store.Reports()[1].AuthorId == Troll.Id);
	From(*Sysop, "s\n");
	Sysop->Key(bbs::key::End);
	Type(*Sysop, "\nn");
	TestTrue("Name taken away", T.Store.GetSystem(Trolls)->Name == "Board " + std::to_string(Trolls));
	Type(*Sysop, "dd");
	TestTrue("Screen cleared", T.Store.GetSystem(Trolls)->Idle.empty() && T.Store.ReportCount() == 1);
	T.Store.SetIdle(Trolls, "Other text", Troll.Id);
	Type(*Plain, "!!");
	TestEqual("A new text is a new report", T.Store.ReportCount(), 2);

	// Mutes, while they are writing.
	From(*Writer, "b\npSpam\nSpam");
	Do(*Moderator, Troll.Id, "Mute for a day");
	TestTrue("Muted", T.Store.GetStanding(Troll.Id).MutedUntil > 0);
	Writer->Key(bbs::key::Send);
	TestTrue("Can't post", Shows(*Writer, "You are muted") && T.Store.Messages(Alex.Id, General).size() == 1);
	const bbs::User TrollAlt = Player(TEXT("steam:4|char:nice"), TEXT("Nice"));
	auto Alt = LogOn(TrollAlt);
	From(*Alt, "b\np");
	TestTrue("Or as another character", Shows(*Alt, "You are muted"));
	From(*Alt, "mw");
	TestTrue("Or by mail", Shows(*Alt, "You are muted"));
	Do(*Moderator, Troll.Id, "Lift the mute");
	TestEqual("Lifted", T.Store.GetStanding(Troll.Id).MutedUntil, int64_t(0));

	// Bans.
	Do(*Moderator, Troll.Id, "Ban for an hour");
	TestTrue("Banned", Ban(Troll) && !Writer->Closed());
	Moderator->Key(bbs::key::Enter);
	TestTrue("The highlight is on what undoes it", Shows(*Moderator, "Press Enter again: Lift the ban"));
	Moderator->Key(bbs::key::Up);
	Writer->Refresh();
	TestTrue("Off within a second", Writer->Closed());
	Alt->Key(bbs::key::Up);
	TestTrue("Every character", Alt->Closed());
	T.Store.ForgetPlayer(Troll.Id);
	TestTrue("Being forgotten is no way out", Ban(Player(TEXT("steam:4|char:troll"), TEXT("Troll"))));
	TestEqual("But what they wrote goes", T.Store.ReportCount(), 0);

	// A moderator who is let go loses the screen that is open.
	TestTrue("Is there", Shows(*Moderator, "Lift the ban"));
	T.Store.SetLevel(Mod.Id, 0);
	Moderator->Key(bbs::key::Enter);
	TestTrue("And then isn't", Shows(*Moderator, "Log off") && !Shows(*Moderator, "Moderate") && Ban(TrollAlt));

	// Nobody can bury the real reports.
	for (int32 i = 0; i < 20; ++i)
	{
		bbs::Report Item;
		Item.TargetId = 1000 + i;
		T.Store.AddReport(Mod.Id, Item);
	}
	TestTrue("Ten an hour", T.Store.AddReport(Mod.Id, bbs::Report{}) == bbs::ReportResult::TooMany && T.Store.ReportCount() == 10);

	// The server's boards.
	From(*Sysop, "s");
	for (int32 i = 0; i < 3; ++i) { Sysop->Key(bbs::key::Down); }
	Type(*Sysop, "\n\nEvents\n");
	TestTrue("Added", Shows(*Sysop, "Added.") && T.Store.Boards(Alex.Id).size() == 3 && T.Store.Boards(Alex.Id)[2].Name == "Events");
	Sysop->Key(bbs::key::Down);
	Type(*Sysop, "r");
	TestTrue("Read-only", T.Store.Boards(Alex.Id)[0].ReadOnly);
	Sysop->Key(bbs::key::Down);
	Type(*Sysop, "dd");
	TestEqual("Deleted", static_cast<int32>(T.Store.Boards(Alex.Id).size()), 2);
	T.Store.Close();
	TestTrue("Opens again", T.Open());
	const auto Boards = T.Store.Boards(Alex.Id);
	TestTrue("The settings don't undo it", Boards.size() == 2 && Boards[0].Name == "General" && Boards[0].ReadOnly && Boards[1].Name == "Events");

	// On a tablet.
	auto Small = LogOn(Boss, 40, 14);
	Type(*Small, "s\n\n");
	TestTrue("All the keys fit", Shows(*Small, "L:Leave P:Player Q"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBbsMoveTest, "HeyoteBBS.Move", Flags)
bool FBbsMoveTest::RunTest(const FString&)
{
	FTestBoard T;
	if (!TestTrue("Opens", T.Open()))
	{
		return false;
	}
	const auto Player = [&T](const TCHAR* Name, int32 Level = 0) { return bbs::User{T.Store.Login(Name, Name, Level), TCHAR_TO_UTF8(Name)}; };
	const bbs::User Alex = Player(TEXT("Alex"));
	const bbs::User Blake = Player(TEXT("Blake"));
	const bbs::User Casey = Player(TEXT("Casey"));
	const bbs::User Boss = Player(TEXT("Boss"), bbs::level::Sysop);
	std::string Gone;
	const auto LogOn = [&](const bbs::User& Who, const char* Key, const char* Name, bool bLeader) {
		bbs::Host Host = MakeHost();
		Host.GroupSystems = true;
		Host.MaxGroupBoards = 3;
		Host.UserGroup = bbs::Group{Key, Name, bLeader};
		Host.GroupExists = [&Gone](const std::string& Group) { return Group != Gone; };
		return MakeUnique<bbs::Session>(T.Store, Host, Who, bbs::Device{"Terminal"});
	};
	const auto From = [](bbs::Session& S, const char* Keys) {
		for (int32 i = 0; i < 8 && !Shows(S, "Log off"); ++i) { S.Key(U'q'); }
		Type(S, Keys);
	};
	const auto Down = [](bbs::Session& S, int32 Times) { for (int32 i = 0; i < Times; ++i) { S.Key(bbs::key::Down); } };
	const auto Count = [&T](int64 Board) { return static_cast<int32>(T.Store.Messages(0, Board).size()); };

	auto Wolf = LogOn(Alex, "w", "Wolves", true);
	From(*Wolf, "r\n\n");
	const int64 Wolves = T.Store.SystemOfGroup("w")->Id;
	const int64 Den = T.Store.Boards(Alex.Id, Wolves)[0].Id;
	T.Store.Post(Alex.Id, Den, "Plans", "Secret", "w");
	T.Store.UpdateBoard(Den, true, false);
	auto Fox = LogOn(Blake, "f", "Foxes", true);

	// Closing, and opening again.
	Type(*Wolf, "q");
	From(*Wolf, "r");
	Down(*Wolf, 6);
	Type(*Wolf, "\n");
	TestTrue("The screen", Shows(*Wolf, "Offer it to a leader") && Shows(*Wolf, "1 board, 1 message"));
	Down(*Wolf, 1);
	Type(*Wolf, "\n");
	TestTrue("Asks first", Shows(*Wolf, "again to close") && T.Store.GetSystem(Wolves).has_value());
	Type(*Wolf, "\n");
	TestTrue("Closed", Shows(*Wolf, "reopen it for 14 days") && !T.Store.GetSystem(Wolves) && !T.Store.SystemOfGroup("w") && T.Store.Systems().size() == 1);
	TestTrue("Nobody can reach its boards", T.Store.Boards(Alex.Id, Wolves).empty() && T.Store.NetworkBoards(1).empty());
	TestTrue("Offers to open it", Shows(*Wolf, "Start a board") && Shows(*Wolf, "Reopen"));
	From(*Fox, "r");
	TestFalse("Not to others", Shows(*Fox, "Reopen"));
	// Another takes the name meanwhile.
	Type(*Fox, "\n");
	for (int32 i = 0; i < 10; ++i) { Fox->Key(bbs::key::Back); }
	Type(*Fox, "Wolves\n");
	const int64 Foxes = T.Store.SystemOfGroup("f")->Id;
	Down(*Wolf, 1);
	Type(*Wolf, "\n\n");
	TestTrue("Open again", T.Store.SystemOfGroup("w")->Id == Wolves && Count(Den) == 1);
	TestTrue("With another name, as that one is taken", T.Store.GetSystem(Wolves)->Name == "Board " + std::to_string(Wolves));

	// An offer needs both sides.
	From(*Wolf, "r");
	Down(*Wolf, 6);
	Type(*Wolf, "\n\nCasey\n");
	TestTrue("Only to a leader", Shows(*Wolf, "doesn't lead a group"));
	for (int32 i = 0; i < 10; ++i) { Wolf->Key(bbs::key::Back); }
	Wolf->Paste("Blake");
	Type(*Wolf, "\n");
	TestTrue("Offered", Shows(*Wolf, "Offered.") && Shows(*Wolf, "Take back the offer") && T.Store.GetSystem(Wolves)->GroupKey == "w");
	From(*Fox, "");
	TestTrue("They are told", Shows(*Fox, "1 new"));
	auto FoxMember = LogOn(Casey, "f", "Foxes", false);
	TestFalse("Members aren't", Shows(*FoxMember, "Run the"));
	From(*Fox, "r");
	Down(*Fox, 6);
	Type(*Fox, "\n");
	Down(*Fox, 2);
	Type(*Fox, "d");
	TestTrue("Declined", Shows(*Fox, "Declined") && T.Store.GroupBoards()[0].OfferedTo.empty());
	// Taken back while the other looks at it, and offered to somebody else.
	T.Store.OfferSystem(Wolves, "f", Blake.Id);
	From(*Fox, "r");
	Down(*Fox, 6);
	Type(*Fox, "\n");
	Down(*Fox, 2);
	T.Store.OfferSystem(Wolves, "bears", Casey.Id);
	Type(*Fox, "d");
	TestTrue("Not theirs to decline", Shows(*Fox, "That has changed") && T.Store.GroupBoards()[0].OfferedTo == "bears");
	// Or only taken back.
	T.Store.OfferSystem(Wolves, "f", Blake.Id);
	From(*Fox, "r");
	Down(*Fox, 6);
	Type(*Fox, "\n");
	Down(*Fox, 2);
	Type(*Fox, "\n");
	TestTrue("Asks first", Shows(*Fox, "again to join it to yours"));
	T.Store.OfferSystem(Wolves, "", 0);
	Type(*Fox, "\n");
	TestTrue("Too late", Shows(*Fox, "That has changed") && T.Store.SystemOfGroup("w").has_value());

	// Together. Fox carried the board, and has too many at first.
	T.Store.SetCarried(Foxes, Den, true);
	T.Store.SetRights(Wolves, Alex.Id, bbs::right::All);
	T.Store.OfferSystem(Wolves, "f", Blake.Id);
	const int64 Extra = T.Store.AddBoard(Foxes, "Two");
	const int64 More = T.Store.AddBoard(Foxes, "Three");
	From(*Fox, "r");
	Down(*Fox, 6);
	Type(*Fox, "\n");
	Down(*Fox, 2);
	Type(*Fox, "\n\n");
	TestTrue("Too many boards", Shows(*Fox, "Too many boards") && T.Store.GetSystem(Wolves).has_value());
	T.Store.DeleteBoard(More);
	Type(*Fox, "\n\n");
	const auto Joined = T.Store.Boards(Blake.Id, Foxes);
	TestTrue("Joined", Shows(*Fox, "Its boards are on yours") && !T.Store.GetSystem(Wolves) && Joined.size() == 3 && Joined[1].Id == Extra && Joined[2].Id == Den && Joined[2].SystemId == Foxes);
	TestEqual("With its messages", Count(Den), 1);
	TestTrue("The two can be told apart", Joined[0].Name == "General" && Joined[2].Name == "General (Board " + std::to_string(Wolves) + ")");
	Wolf->Key(bbs::key::Up);
	TestTrue("The old leader has nothing left", !T.Store.SystemOfGroup("w"));

	// What they wrote counts as the new group's own, so it isn't the first to go.
	T.Store.Close();
	FBbsLimits Limits{500, 200};
	Limits.PerGroup = 2;
	TestTrue("Opens again", T.Open(Limits));
	T.Store.Post(Blake.Id, Den, "New", "Text", "f");
	T.Store.Post(Casey.Id, Den, "Newer", "Text", "f");
	TestTrue("Oldest first, as their own", Count(Den) == 2 && T.Store.Messages(0, Den)[1].Subject == "New");

	// A tribe that is gone. Its last leader is only a member of the new one.
	T.Store.SetGroup(Casey.Id, bbs::Group{"b", "Bears", true});
	const int64 Bears = T.Store.CreateSystem("b", "Bears");
	T.Store.AddBoard(Bears, "Cave");
	T.Store.DeleteBoard(Extra);
	auto Heir = LogOn(Casey, "f", "Foxes", false);
	TestFalse("Not while it exists", Shows(*Heir, "Run the"));
	Gone = "b";
	Heir->Refresh();
	TestTrue("Once it is gone", Shows(*Heir, "Run the Foxes"));
	Type(*Heir, "r");
	Down(*Heir, 1);
	Type(*Heir, "\n");
	TestTrue("Asks first", Shows(*Heir, "Your leader decides"));
	Type(*Heir, "\n");
	TestTrue("It is still up to the leader", Shows(*Heir, "can take it over now") && T.Store.GetSystem(Bears)->GroupKey == "b");
	From(*Fox, "");
	TestTrue("Who is told", Shows(*Fox, "1 new"));

	// A sysop can do all of it for them.
	T.Store.OfferSystem(Bears, "", 0);
	auto Sysop = LogOn(Boss, "", "", false);
	From(*Sysop, "s");
	Down(*Sysop, 4);
	Type(*Sysop, "\n");
	TestTrue("Lists them", Shows(*Sysop, "Bears") && Shows(*Sysop, "Casey"));
	Sysop->Key(bbs::key::End);
	Type(*Sysop, "cc");
	TestTrue("Closes", Shows(*Sysop, "closed") && !T.Store.GetSystem(Bears));
	Type(*Sysop, "cc");
	TestTrue("Reopens", T.Store.SystemOfGroup("b")->Id == Bears);
	// Closed by its leader while the sysop looks at the list.
	T.Store.CloseSystem(Bears);
	Type(*Sysop, "c");
	TestTrue("Looks again first", Shows(*Sysop, "That has changed") && !T.Store.GetSystem(Bears));
	Type(*Sysop, "cc");
	TestTrue("Then reopens it", T.Store.SystemOfGroup("b")->Id == Bears);
	Type(*Sysop, "gBoss\n");
	TestTrue("Not to somebody with no group", Shows(*Sysop, "isn't in a group"));
	for (int32 i = 0; i < 5; ++i) { Sysop->Key(bbs::key::Back); }
	Type(*Sysop, "Blake\n");
	TestTrue("Asks first", Shows(*Sysop, "Enter again: to Blake"));
	Type(*Sysop, "\n");
	TestTrue("Given", Shows(*Sysop, "Given.") && !T.Store.GetSystem(Bears) && T.Store.Boards(Blake.Id, Foxes).size() == 3);
	TestTrue("And it is in the log", T.Store.StaffLog()[0].What.find("to the group of Blake") != std::string::npos);

	// The server's own can't be closed or given away.
	TestTrue("Not the server's", !T.Store.CloseSystem(1) && !T.Store.MoveSystem(1, "f") && T.Store.GetSystem(1).has_value());
	T.Store.CloseSystem(Foxes);
	T.Store.DeleteOldSystems();
	TestEqual("Closed ones are kept for now", static_cast<int32>(T.Store.GroupBoards().size()), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBbsBackupTest, "HeyoteBBS.Backup", Flags)
bool FBbsBackupTest::RunTest(const FString&)
{
	FTestBoard T;
	// A folder of its own, as backups go beside the database.
	const FString Folder = FPaths::CreateTempFilename(*(FPaths::ProjectSavedDir() / TEXT("HeyoteBBS")), TEXT("backup"), TEXT(""));
	T.Path = Folder / TEXT("board.sqlite");
	ON_SCOPE_EXIT
	{
		T.Store.Close();
		IFileManager::Get().DeleteDirectory(*Folder, false, true);
	};
	if (!TestTrue("Opens", T.Open()))
	{
		return false;
	}
	const int64 Alex = T.Store.Login(TEXT("a"), TEXT("Alex"));
	const int64 General = T.Store.Boards(Alex)[0].Id;
	const auto Post = [&](const char* Subject) { T.Store.Post(Alex, General, Subject, "Text with an \xC3\xA9"); };
	Post("Before");
	TestTrue("One is due", BbsBackup::IsDue(T.Path) && !BbsBackup::Newest(T.Path));
	const FString Name = BbsBackup::Make(T.Store, T.Path, TEXT("daily"), 2);
	TestTrue("Made", !Name.IsEmpty() && BbsBackup::List(T.Path).Num() == 1 && !BbsBackup::IsDue(T.Path));
	Post("After");

	// Only so many are kept, of each kind. Old ones, files that aren't backups, and those of another board.
	const FString Backups = Folder / TEXT("Backups");
	IFileManager& Files = IFileManager::Get();
	for (const TCHAR* Other : {TEXT("board-20200101-000000-daily.sqlite"), TEXT("board-20200102-000000-daily.sqlite"), TEXT("board-20200101-000000-upgrade.sqlite"),
							   TEXT("board-2-20200101-000000-daily.sqlite"), TEXT("board-my-own-daily.sqlite")})
	{
		Files.Copy(*(Backups / Other), *(Backups / Name));
	}
	TestEqual("Lists this board's", BbsBackup::List(T.Path).Num(), 4);
	BbsBackup::Make(T.Store, T.Path, TEXT("manual"), 2);
	TestEqual("Another kind doesn't push them out", BbsBackup::List(T.Path, TEXT("daily")).Num(), 3);
	BbsBackup::Make(T.Store, T.Path, TEXT("daily"), 2);
	const TArray<FString> Daily = BbsBackup::List(T.Path, TEXT("daily"));
	TestTrue("The oldest go", Daily.Num() <= 2 && !Daily.Contains(TEXT("board-20200101-000000-daily.sqlite")) && Files.FileExists(*(Backups / TEXT("board-20200101-000000-upgrade.sqlite"))));
	TestTrue("Not what isn't ours", Files.FileExists(*(Backups / TEXT("board-2-20200101-000000-daily.sqlite"))) && Files.FileExists(*(Backups / TEXT("board-my-own-daily.sqlite"))));

	// The one that is being restored stays, though it is the oldest.
	const FString Oldest = Daily[0];
	for (const TCHAR* Other : {TEXT("board-20300101-000000-daily.sqlite"), TEXT("board-20300102-000000-daily.sqlite")})
	{
		Files.Copy(*(Backups / Other), *(Backups / Name));
	}
	BbsBackup::Make(T.Store, T.Path, TEXT("daily"), 2, Oldest);
	TestTrue("Spared", BbsBackup::List(T.Path, TEXT("daily")).Contains(Oldest) && BbsBackup::List(T.Path, TEXT("daily")).Num() == 3);

	// Back to the first, which is now only here under its old name.
	T.Store.Close();
	FString Error;
	TestFalse("No paths", BbsBackup::Restore(T.Path, TEXT("../board.sqlite"), Error));
	FFileHelper::SaveStringToFile(TEXT("This is no database"), *(Backups / TEXT("board-20200103-000000-daily.sqlite")));
	TestFalse("Not a damaged one", BbsBackup::Restore(T.Path, TEXT("board-20200103-000000-daily.sqlite"), Error));
	TestTrue("Which changes nothing", T.Open() && T.Store.Messages(Alex, General).size() == 2);
	T.Store.Close();
	TestTrue("A closed one is kept as it is", BbsBackup::KeepUnopened(T.Path, FString()) && BbsBackup::List(T.Path, TEXT("unopened")).Num() == 1);
	TestTrue("Restored", BbsBackup::Restore(T.Path, TEXT("board-20200101-000000-upgrade.sqlite"), Error));
	TestTrue("As it was", T.Open() && T.Store.Messages(Alex, General).size() == 1 && T.Store.Messages(Alex, General)[0].Subject == "Before");
	TestTrue("All of it", T.Store.Read(Alex, T.Store.Messages(Alex, General)[0].Id)->Body == "Text with an \xC3\xA9");

	// A large board, as everyone waits for it.
	const std::string Long(4000, 'x');
	for (int32 i = 0; i < 400; ++i) { T.Store.Post(Alex, General, "Long", Long); }
	const double Start = FPlatformTime::Seconds();
	TestFalse("Large", BbsBackup::Make(T.Store, T.Path, TEXT("manual"), 2).IsEmpty());
	AddInfo(FString::Printf(TEXT("1.6 MB took %.0f ms"), (FPlatformTime::Seconds() - Start) * 1000.0));
	return true;
}

#endif
