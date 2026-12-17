// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#include "BbsStore.h"

#include "BbsSettings.h"
#include "HAL/FileManager.h"
#include "HeyoteBBSLog.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

static constexpr int32 SchemaVersion = 2;

static FString ToFString(const std::string& S)
{
	return FString(FUTF8ToTCHAR(S.data(), static_cast<int32>(S.size())));
}

static std::string ToUtf8(const FString& S)
{
	const FTCHARToUTF8 Text(*S, S.Len());
	return std::string(reinterpret_cast<const char*>(Text.Get()), static_cast<size_t>(Text.Length()));
}

static int64 GetInt(const FSQLitePreparedStatement& Row, int32 Column)
{
	int64 Value = 0;
	Row.GetColumnValueByIndex(Column, Value);
	return Value;
}

static std::string GetText(const FSQLitePreparedStatement& Row, int32 Column)
{
	FString Value;
	Row.GetColumnValueByIndex(Column, Value);
	return ToUtf8(Value);
}

static int64 Now()
{
	return FDateTime::UtcNow().ToUnixTimestamp();
}

// Unreal sets an empty string as NULL, so text that may be empty needs IFNULL in the SQL.
template <typename... Ts>
bool FBbsStore::Query(const TCHAR* Sql, FRow Row, const Ts&... Values)
{
	FSQLitePreparedStatement Statement = Db.PrepareStatement(Sql);
	int32 Index = 0;
	bool bOk = Statement.IsValid();
	((bOk = bOk && Statement.SetBindingValueByIndex(++Index, Values)), ...);
	bOk = bOk && Statement.Execute([&Row](const FSQLitePreparedStatement& S) {
		Row(S);
		return ESQLitePreparedStatementExecuteRowResult::Continue;
	}) != INDEX_NONE;
	if (!bOk)
	{
		UE_LOG(LogHeyoteBBS, Error, TEXT("Database error: %s in: %s"), *Db.GetLastError(), Sql);
	}
	return bOk;
}

template <typename... Ts>
bool FBbsStore::Run(const TCHAR* Sql, const Ts&... Values)
{
	return Query(Sql, [](const FSQLitePreparedStatement&) {}, Values...);
}

FBbsStore::~FBbsStore()
{
	Close();
}

void FBbsStore::Close()
{
	if (Db.IsValid())
	{
		Db.Close();
	}
}

bool FBbsStore::Open(const FString& Path, const FString& SystemName, const TArray<FBbsBoardSettings>& Boards, int32 InMaxMessages, int32 InMaxMail, FString& OutError)
{
	MaxMessages = InMaxMessages;
	MaxMail = InMaxMail;
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
	if (!Db.Open(*Path, ESQLiteDatabaseOpenMode::ReadWriteCreate))
	{
		OutError = FString::Printf(TEXT("unable to open %s"), *Path);
		return false;
	}
	int32 Version = 0;
	Db.GetUserVersion(Version);
	if (Version > SchemaVersion)
	{
		OutError = FString::Printf(TEXT("%s was made by a newer version of HeyoteBBS"), *Path);
		Close();
		return false;
	}

	bool bOk = Db.Execute(TEXT("BEGIN IMMEDIATE"));
	if (Version == 0)
	{
		static const TCHAR* Tables[] = {
			TEXT("CREATE TABLE info(key TEXT PRIMARY KEY, value TEXT NOT NULL)"),
			TEXT("CREATE TABLE players(id INTEGER PRIMARY KEY AUTOINCREMENT, identity TEXT NOT NULL UNIQUE, name TEXT NOT NULL, last_seen INTEGER NOT NULL)"),
			TEXT("CREATE INDEX players_name ON players(name COLLATE NOCASE)"),
			TEXT("CREATE TABLE boards(id INTEGER PRIMARY KEY AUTOINCREMENT, tag TEXT NOT NULL UNIQUE, name TEXT NOT NULL, description TEXT NOT NULL, read_only INTEGER NOT NULL, position INTEGER NOT NULL)"),
			TEXT("CREATE TABLE messages(id INTEGER PRIMARY KEY AUTOINCREMENT, board_id INTEGER NOT NULL, author_id INTEGER NOT NULL, subject TEXT NOT NULL, body TEXT NOT NULL, posted_at INTEGER NOT NULL)"),
			TEXT("CREATE INDEX messages_board ON messages(board_id, id)"),
			TEXT("CREATE TABLE message_reads(player_id INTEGER NOT NULL, message_id INTEGER NOT NULL, PRIMARY KEY(player_id, message_id)) WITHOUT ROWID"),
			TEXT("CREATE INDEX message_reads_message ON message_reads(message_id)"),
			TEXT("CREATE TABLE mail(id INTEGER PRIMARY KEY AUTOINCREMENT, from_id INTEGER NOT NULL, to_id INTEGER NOT NULL, subject TEXT NOT NULL, body TEXT NOT NULL, sent_at INTEGER NOT NULL, is_read INTEGER NOT NULL DEFAULT 0)"),
			TEXT("CREATE INDEX mail_to ON mail(to_id, id)"),
			TEXT("CREATE TABLE blocks(player_id INTEGER NOT NULL, other_id INTEGER NOT NULL, PRIMARY KEY(player_id, other_id)) WITHOUT ROWID"),
		};
		for (const TCHAR* Sql : Tables)
		{
			bOk = bOk && Db.Execute(Sql);
		}
		bOk = bOk && Run(TEXT("INSERT INTO info(key, value) VALUES('board_id', ?)"), FGuid::NewGuid().ToString(EGuidFormats::Digits));
	}
	if (Version < 2)
	{
		// Group-run systems. The server's own is the first.
		static const TCHAR* Changes[] = {
			TEXT("CREATE TABLE systems(id INTEGER PRIMARY KEY AUTOINCREMENT, group_key TEXT UNIQUE, name TEXT NOT NULL, visitors INTEGER NOT NULL DEFAULT 0)"),
			TEXT("INSERT INTO systems(id, group_key, name, visitors) VALUES(1, NULL, '', 2)"),
			TEXT("ALTER TABLE boards ADD COLUMN system_id INTEGER NOT NULL DEFAULT 1"),
			TEXT("ALTER TABLE boards ADD COLUMN shared INTEGER NOT NULL DEFAULT 0"),
			TEXT("CREATE TABLE carries(system_id INTEGER NOT NULL, board_id INTEGER NOT NULL, PRIMARY KEY(system_id, board_id)) WITHOUT ROWID"),
		};
		for (const TCHAR* Sql : Changes)
		{
			bOk = bOk && Db.Execute(Sql);
		}
		bOk = bOk && Db.SetUserVersion(SchemaVersion);
	}
	bOk = bOk && Run(TEXT("UPDATE systems SET name = IFNULL(?, '') WHERE id = 1"), SystemName);
	// A board that is no longer in the settings is hidden, not deleted.
	bOk = bOk && Run(TEXT("UPDATE boards SET position = -1 WHERE system_id = 1"));
	for (int32 i = 0; i < Boards.Num(); ++i)
	{
		const FBbsBoardSettings& B = Boards[i];
		if (B.Tag.IsEmpty())
		{
			UE_LOG(LogHeyoteBBS, Warning, TEXT("Board \"%s\" has no tag, so it was left out."), *B.Name);
			continue;
		}
		bOk = bOk && Run(TEXT("INSERT INTO boards(tag, name, description, read_only, position, shared) VALUES(?, ?, IFNULL(?, ''), ?, ?, ?) "
							  "ON CONFLICT(tag) DO UPDATE SET name = excluded.name, description = excluded.description, read_only = excluded.read_only, position = excluded.position, shared = excluded.shared"),
						 B.Tag, B.Name.IsEmpty() ? B.Tag : B.Name, B.Description, int32(B.bReadOnly), i, int32(B.bShared));
	}
	bOk = bOk && Query(TEXT("SELECT value FROM info WHERE key = 'board_id'"), [this](const FSQLitePreparedStatement& Row) { Row.GetColumnValueByIndex(0, BoardId); });
	bOk = bOk && !BoardId.IsEmpty();
	bOk = bOk && Db.Execute(TEXT("COMMIT"));
	if (!bOk)
	{
		OutError = FString::Printf(TEXT("unable to set up %s: %s"), *Path, *Db.GetLastError());
		Db.Execute(TEXT("ROLLBACK"));
		Close();
	}
	return bOk;
}

int64 FBbsStore::Login(const FString& Identity, const FString& Name)
{
	int64 Id = 0;
	const auto GetId = [&Id](const FSQLitePreparedStatement& Row) { Id = GetInt(Row, 0); };
	// Not INSERT ... ON CONFLICT, which uses up a player number every time.
	if (Query(TEXT("UPDATE players SET name = ?, last_seen = ? WHERE identity = ? RETURNING id"), GetId, Name, Now(), Identity) && Id == 0)
	{
		Query(TEXT("INSERT INTO players(identity, name, last_seen) VALUES(?, ?, ?) RETURNING id"), GetId, Identity, Name, Now());
	}
	return Id;
}

bool FBbsStore::ForgetPlayer(int64 PlayerId)
{
	int64 Found = 0;
	Query(TEXT("SELECT COUNT(*) FROM players WHERE id = ?"), [&Found](const FSQLitePreparedStatement& Row) { Found = GetInt(Row, 0); }, PlayerId);
	if (Found == 0)
	{
		return false;
	}
	bool bOk = Db.Execute(TEXT("BEGIN IMMEDIATE"));
	bOk = bOk && Run(TEXT("DELETE FROM message_reads WHERE player_id = ? OR message_id IN (SELECT id FROM messages WHERE author_id = ?)"), PlayerId, PlayerId);
	bOk = bOk && Run(TEXT("DELETE FROM messages WHERE author_id = ?"), PlayerId);
	bOk = bOk && Run(TEXT("DELETE FROM mail WHERE from_id = ? OR to_id = ?"), PlayerId, PlayerId);
	bOk = bOk && Run(TEXT("DELETE FROM blocks WHERE player_id = ? OR other_id = ?"), PlayerId, PlayerId);
	bOk = bOk && Run(TEXT("DELETE FROM players WHERE id = ?"), PlayerId);
	return Db.Execute(bOk ? TEXT("COMMIT") : TEXT("ROLLBACK")) && bOk;
}

std::vector<bbs::Board> FBbsStore::Boards(int64_t UserId, int64_t SystemId)
{
	std::vector<bbs::Board> Out;
	// The system's own boards come before those it carries.
	Query(TEXT("SELECT b.id, b.tag, b.name, b.description, b.read_only, COUNT(m.id), COUNT(m.id) - COUNT(r.message_id), b.system_id, s.name, b.shared FROM boards b "
			   "JOIN systems s ON s.id = b.system_id "
			   "LEFT JOIN messages m ON m.board_id = b.id AND m.author_id NOT IN (SELECT other_id FROM blocks WHERE player_id = ?) "
			   "LEFT JOIN message_reads r ON r.message_id = m.id AND r.player_id = ? "
			   "WHERE b.position >= 0 AND (b.system_id = ? OR (b.shared = 1 AND b.id IN (SELECT board_id FROM carries WHERE system_id = ?))) "
			   "GROUP BY b.id ORDER BY b.system_id <> ?, b.system_id, b.position, b.id"),
		  [&Out](const FSQLitePreparedStatement& Row) {
			  bbs::Board B;
			  B.Id = GetInt(Row, 0);
			  B.Tag = GetText(Row, 1);
			  B.Name = GetText(Row, 2);
			  B.Description = GetText(Row, 3);
			  B.ReadOnly = GetInt(Row, 4) != 0;
			  B.Messages = static_cast<int>(GetInt(Row, 5));
			  B.Unread = static_cast<int>(GetInt(Row, 6));
			  B.SystemId = GetInt(Row, 7);
			  B.SystemName = GetText(Row, 8);
			  B.Shared = GetInt(Row, 9) != 0;
			  Out.push_back(std::move(B));
		  },
		  int64(UserId), int64(UserId), int64(SystemId), int64(SystemId), int64(SystemId));
	return Out;
}

static bbs::System GetSystemRow(const FSQLitePreparedStatement& Row)
{
	return bbs::System{GetInt(Row, 0), GetText(Row, 1), GetText(Row, 2), static_cast<bbs::Visitors>(FMath::Clamp<int64>(GetInt(Row, 3), 0, 2))};
}

std::vector<bbs::System> FBbsStore::Systems()
{
	std::vector<bbs::System> Out;
	Query(TEXT("SELECT id, name, IFNULL(group_key, ''), visitors FROM systems ORDER BY id"), [&Out](const FSQLitePreparedStatement& Row) { Out.push_back(GetSystemRow(Row)); });
	return Out;
}

std::optional<bbs::System> FBbsStore::GetSystem(int64_t SystemId)
{
	std::optional<bbs::System> Out;
	Query(TEXT("SELECT id, name, IFNULL(group_key, ''), visitors FROM systems WHERE id = ?"), [&Out](const FSQLitePreparedStatement& Row) { Out = GetSystemRow(Row); }, int64(SystemId));
	return Out;
}

std::optional<bbs::System> FBbsStore::SystemOfGroup(const std::string& GroupKey)
{
	std::optional<bbs::System> Out;
	Query(TEXT("SELECT id, name, group_key, visitors FROM systems WHERE group_key = ?"), [&Out](const FSQLitePreparedStatement& Row) { Out = GetSystemRow(Row); }, ToFString(GroupKey));
	return Out;
}

bool FBbsStore::IsNameTaken(const FString& Name, int64 ExceptSystemId)
{
	int64 Count = 0;
	Query(TEXT("SELECT COUNT(*) FROM systems WHERE name = ? COLLATE NOCASE AND id <> ?"), [&Count](const FSQLitePreparedStatement& Row) { Count = GetInt(Row, 0); }, Name, ExceptSystemId);
	return Count > 0;
}

int64_t FBbsStore::CreateSystem(const std::string& GroupKey, const std::string& Name)
{
	int64 Id = 0;
	if (!GroupKey.empty() && !Name.empty() && !IsNameTaken(ToFString(Name), 0))
	{
		Query(TEXT("INSERT INTO systems(group_key, name) VALUES(?, ?) RETURNING id"), [&Id](const FSQLitePreparedStatement& Row) { Id = GetInt(Row, 0); }, ToFString(GroupKey), ToFString(Name));
	}
	return Id;
}

bool FBbsStore::UpdateSystem(int64_t SystemId, const std::string& Name, bbs::Visitors Access)
{
	return !Name.empty() && !IsNameTaken(ToFString(Name), SystemId) &&
		   Run(TEXT("UPDATE systems SET name = ?, visitors = ? WHERE id = ? AND id <> 1"), ToFString(Name), static_cast<int32>(Access), int64(SystemId));
}

int64_t FBbsStore::AddBoard(int64_t SystemId, const std::string& Name)
{
	int64 Id = 0;
	// Only the boards in the settings need a tag that means something.
	Query(TEXT("INSERT INTO boards(tag, name, description, read_only, position, system_id) VALUES(?, ?, '', 0, 0, ?) RETURNING id"),
		  [&Id](const FSQLitePreparedStatement& Row) { Id = GetInt(Row, 0); }, FGuid::NewGuid().ToString(EGuidFormats::Digits), ToFString(Name), int64(SystemId));
	return Id;
}

bool FBbsStore::UpdateBoard(int64_t InBoardId, bool bShared, bool bReadOnly)
{
	return Run(TEXT("UPDATE boards SET shared = ?, read_only = ? WHERE id = ?"), int32(bShared), int32(bReadOnly), int64(InBoardId));
}

bool FBbsStore::DeleteBoardsWhere(const TCHAR* Condition, int64 Id)
{
	const FString Boards = FString::Printf(TEXT("(SELECT id FROM boards WHERE system_id <> 1 AND %s = ?)"), Condition);
	return Run(*(TEXT("DELETE FROM message_reads WHERE message_id IN (SELECT id FROM messages WHERE board_id IN ") + Boards + TEXT(")")), Id) &&
		   Run(*(TEXT("DELETE FROM messages WHERE board_id IN ") + Boards), Id) && Run(*(TEXT("DELETE FROM carries WHERE board_id IN ") + Boards), Id) &&
		   Run(*(TEXT("DELETE FROM boards WHERE id IN ") + Boards), Id);
}

bool FBbsStore::DeleteBoard(int64_t InBoardId)
{
	const bool bOk = Db.Execute(TEXT("BEGIN IMMEDIATE")) && DeleteBoardsWhere(TEXT("id"), InBoardId);
	return Db.Execute(bOk ? TEXT("COMMIT") : TEXT("ROLLBACK")) && bOk;
}

bool FBbsStore::DeleteSystem(int64 SystemId)
{
	if (SystemId == bbs::kMainSystem || !GetSystem(SystemId))
	{
		return false;
	}
	const bool bOk = Db.Execute(TEXT("BEGIN IMMEDIATE")) && DeleteBoardsWhere(TEXT("system_id"), SystemId) &&
					 Run(TEXT("DELETE FROM carries WHERE system_id = ?"), SystemId) && Run(TEXT("DELETE FROM systems WHERE id = ?"), SystemId);
	return Db.Execute(bOk ? TEXT("COMMIT") : TEXT("ROLLBACK")) && bOk;
}

std::vector<bbs::Board> FBbsStore::NetworkBoards(int64_t SystemId)
{
	std::vector<bbs::Board> Out;
	Query(TEXT("SELECT b.id, b.name, b.system_id, s.name, b.id IN (SELECT board_id FROM carries WHERE system_id = ?) FROM boards b JOIN systems s ON s.id = b.system_id "
			   "WHERE b.shared = 1 AND b.position >= 0 AND b.system_id <> ? ORDER BY b.system_id, b.position, b.id"),
		  [&Out](const FSQLitePreparedStatement& Row) {
			  bbs::Board B;
			  B.Id = GetInt(Row, 0);
			  B.Name = GetText(Row, 1);
			  B.SystemId = GetInt(Row, 2);
			  B.SystemName = GetText(Row, 3);
			  B.Shared = true;
			  B.Carried = GetInt(Row, 4) != 0;
			  Out.push_back(std::move(B));
		  },
		  int64(SystemId), int64(SystemId));
	return Out;
}

void FBbsStore::SetCarried(int64_t SystemId, int64_t InBoardId, bool bCarried)
{
	Run(bCarried ? TEXT("INSERT OR IGNORE INTO carries(system_id, board_id) VALUES(?, ?)") : TEXT("DELETE FROM carries WHERE system_id = ? AND board_id = ?"),
		int64(SystemId), int64(InBoardId));
}

static bbs::Message GetMessageRow(const FSQLitePreparedStatement& Row)
{
	bbs::Message M;
	M.Id = GetInt(Row, 0);
	M.AuthorId = GetInt(Row, 1);
	M.Author = GetText(Row, 2);
	M.Subject = GetText(Row, 3);
	M.PostedAt = GetInt(Row, 4);
	M.Unread = GetInt(Row, 5) != 0;
	return M;
}

std::vector<bbs::Message> FBbsStore::Messages(int64_t UserId, int64_t InBoardId)
{
	std::vector<bbs::Message> Out;
	Query(TEXT("SELECT m.id, m.author_id, p.name, m.subject, m.posted_at, r.message_id IS NULL FROM messages m JOIN players p ON p.id = m.author_id "
			   "LEFT JOIN message_reads r ON r.message_id = m.id AND r.player_id = ? "
			   "WHERE m.board_id = ? AND m.author_id NOT IN (SELECT other_id FROM blocks WHERE player_id = ?) ORDER BY m.id DESC"),
		  [&Out](const FSQLitePreparedStatement& Row) { Out.push_back(GetMessageRow(Row)); }, int64(UserId), int64(InBoardId), int64(UserId));
	return Out;
}

std::optional<bbs::Message> FBbsStore::Read(int64_t UserId, int64_t MessageId)
{
	std::optional<bbs::Message> Out;
	Query(TEXT("SELECT m.id, m.author_id, p.name, m.subject, m.posted_at, 0, m.body FROM messages m JOIN players p ON p.id = m.author_id WHERE m.id = ?"),
		  [&Out](const FSQLitePreparedStatement& Row) {
			  Out = GetMessageRow(Row);
			  Out->Body = GetText(Row, 6);
		  },
		  int64(MessageId));
	if (Out)
	{
		Run(TEXT("INSERT OR IGNORE INTO message_reads(player_id, message_id) VALUES(?, ?)"), int64(UserId), int64(MessageId));
	}
	return Out;
}

bool FBbsStore::Post(int64_t UserId, int64_t InBoardId, const std::string& Subject, const std::string& Body)
{
	bool bOk = Db.Execute(TEXT("BEGIN IMMEDIATE"));
	bOk = bOk && Run(TEXT("INSERT INTO messages(board_id, author_id, subject, body, posted_at) VALUES(?, ?, IFNULL(?, ''), IFNULL(?, ''), ?)"), int64(InBoardId), int64(UserId),
					 ToFString(Subject), ToFString(Body), Now());
	// Your own post isn't new to you.
	bOk = bOk && Run(TEXT("INSERT INTO message_reads(player_id, message_id) VALUES(?, last_insert_rowid())"), int64(UserId));
	bOk = bOk && Run(TEXT("DELETE FROM messages WHERE board_id = ? AND id NOT IN (SELECT id FROM messages WHERE board_id = ? ORDER BY id DESC LIMIT ?)"),
					 int64(InBoardId), int64(InBoardId), MaxMessages);
	bOk = bOk && Run(TEXT("DELETE FROM message_reads WHERE message_id NOT IN (SELECT id FROM messages)"));
	return Db.Execute(bOk ? TEXT("COMMIT") : TEXT("ROLLBACK")) && bOk;
}

bool FBbsStore::DeleteMessage(int64_t MessageId)
{
	return Run(TEXT("DELETE FROM message_reads WHERE message_id = ?"), int64(MessageId)) && Run(TEXT("DELETE FROM messages WHERE id = ?"), int64(MessageId));
}

int FBbsStore::UnreadMail(int64_t UserId)
{
	int64 Count = 0;
	Query(TEXT("SELECT COUNT(*) FROM mail WHERE to_id = ? AND is_read = 0"), [&Count](const FSQLitePreparedStatement& Row) { Count = GetInt(Row, 0); }, int64(UserId));
	return static_cast<int>(Count);
}

std::vector<bbs::Message> FBbsStore::Mail(int64_t UserId)
{
	std::vector<bbs::Message> Out;
	Query(TEXT("SELECT m.id, m.from_id, p.name, m.subject, m.sent_at, m.is_read = 0 FROM mail m JOIN players p ON p.id = m.from_id WHERE m.to_id = ? ORDER BY m.id DESC"),
		  [&Out](const FSQLitePreparedStatement& Row) { Out.push_back(GetMessageRow(Row)); }, int64(UserId));
	return Out;
}

std::optional<bbs::Message> FBbsStore::ReadMail(int64_t UserId, int64_t MailId)
{
	std::optional<bbs::Message> Out;
	Query(TEXT("SELECT m.id, m.from_id, p.name, m.subject, m.sent_at, 0, m.body FROM mail m JOIN players p ON p.id = m.from_id WHERE m.id = ? AND m.to_id = ?"),
		  [&Out](const FSQLitePreparedStatement& Row) {
			  Out = GetMessageRow(Row);
			  Out->Body = GetText(Row, 6);
		  },
		  int64(MailId), int64(UserId));
	if (Out)
	{
		Run(TEXT("UPDATE mail SET is_read = 1 WHERE id = ?"), int64(MailId));
	}
	return Out;
}

bool FBbsStore::SendMail(int64_t FromId, int64_t ToId, const std::string& Subject, const std::string& Body)
{
	if (IsBlocked(ToId, FromId))
	{
		return false;
	}
	bool bOk = Db.Execute(TEXT("BEGIN IMMEDIATE"));
	bOk = bOk && Run(TEXT("INSERT INTO mail(from_id, to_id, subject, body, sent_at) VALUES(?, ?, IFNULL(?, ''), IFNULL(?, ''), ?)"), int64(FromId), int64(ToId), ToFString(Subject),
					 ToFString(Body), Now());
	bOk = bOk && Run(TEXT("DELETE FROM mail WHERE to_id = ? AND id NOT IN (SELECT id FROM mail WHERE to_id = ? ORDER BY id DESC LIMIT ?)"), int64(ToId),
					 int64(ToId), MaxMail);
	return Db.Execute(bOk ? TEXT("COMMIT") : TEXT("ROLLBACK")) && bOk;
}

bool FBbsStore::DeleteMail(int64_t UserId, int64_t MailId)
{
	return Run(TEXT("DELETE FROM mail WHERE id = ? AND to_id = ?"), int64(MailId), int64(UserId));
}

std::vector<bbs::User> FBbsStore::FindUsers(const std::string& NameOrNumber)
{
	std::vector<bbs::User> Out;
	const auto Add = [&Out](const FSQLitePreparedStatement& Row) { Out.push_back(bbs::User{GetInt(Row, 0), GetText(Row, 1)}); };
	const FString Text = ToFString(NameOrNumber);
	if (Text.StartsWith(TEXT("#")))
	{
		Query(TEXT("SELECT id, name FROM players WHERE id = ?"), Add, FCString::Atoi64(*Text.Mid(1)));
	}
	else
	{
		Query(TEXT("SELECT id, name FROM players WHERE name = ? COLLATE NOCASE ORDER BY last_seen DESC LIMIT 10"), Add, Text);
	}
	return Out;
}

void FBbsStore::SetBlocked(int64_t UserId, int64_t OtherId, bool bBlocked)
{
	Run(bBlocked ? TEXT("INSERT OR IGNORE INTO blocks(player_id, other_id) VALUES(?, ?)") : TEXT("DELETE FROM blocks WHERE player_id = ? AND other_id = ?"),
		int64(UserId), int64(OtherId));
}

bool FBbsStore::IsBlocked(int64_t UserId, int64_t OtherId)
{
	int64 Count = 0;
	Query(TEXT("SELECT COUNT(*) FROM blocks WHERE player_id = ? AND other_id = ?"), [&Count](const FSQLitePreparedStatement& Row) { Count = GetInt(Row, 0); },
		  int64(UserId), int64(OtherId));
	return Count > 0;
}
