// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "BbsIdentity.h"
#include "BbsSettings.h"
#include "BbsStore.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"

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
		bool Open(int32 MaxMessages = 500, int32 MaxMail = 200) { return Store.Open(Path, TEXT("Test"), Boards, MaxMessages, MaxMail, Error); }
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

	TestTrue("Forgets", T.Store.ForgetPlayer(Alex));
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
		D->Key(Random.RandRange(0, 1) ? Keys[Random.RandRange(0, 15)] : static_cast<char32_t>(0xE001 + Random.RandRange(0, 12)));
		if (D->Closed())
		{
			D.emplace(T.Store, MakeLeader(), Alex, bbs::Device{"Tiny", Random.RandRange(1, 140), Random.RandRange(1, 70)});
		}
	}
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
	TestTrue("Connected", Shows(A, "Connected to Wolves") && Shows(A, "Hang up"));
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

#endif
