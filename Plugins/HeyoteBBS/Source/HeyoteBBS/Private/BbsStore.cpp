// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#include "BbsStore.h"

#include "BbsStrings.h"
#include "BbsBackup.h"
#include "BbsSettings.h"
#include "HAL/FileManager.h"
#include "HeyoteBBSLog.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

static constexpr int32 SchemaVersion = 17;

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

// The account behind a player's identity, which can have a character after it. Not in an identity that is only a
// character's name, as that can look like anything.
static const TCHAR* AccountSql = TEXT("CASE WHEN identity NOT LIKE 'char:%' AND instr(identity, '|char:') > 0 THEN substr(identity, 1, instr(identity, '|char:') - 1) ELSE identity END");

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

bool FBbsStore::Open(const FString& Path, const FString& SystemName, const TArray<FBbsBoardSettings>& Boards, const FBbsLimits& InLimits, FString& OutError)
{
	Limits = InLimits;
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

	if (Version > 0 && Version < SchemaVersion && BbsBackup::Make(*this, Path, TEXT("upgrade"), 3).IsEmpty())
	{
		// An upgrade either works or changes nothing, so it can go on.
		UE_LOG(LogHeyoteBBS, Warning, TEXT("Unable to back up %s before upgrading it."), *Path);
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
	}
	if (Version < 3)
	{
		bOk = bOk && Db.Execute(TEXT("ALTER TABLE messages ADD COLUMN pinned INTEGER NOT NULL DEFAULT 0"));
		bOk = bOk && Db.Execute(TEXT("ALTER TABLE mail ADD COLUMN saved INTEGER NOT NULL DEFAULT 0"));
		// Who a post counts against: the author's group when they wrote it, or else the author.
		bOk = bOk && Db.Execute(TEXT("ALTER TABLE messages ADD COLUMN counts_for TEXT NOT NULL DEFAULT ''"));
		bOk = bOk && Db.Execute(TEXT("UPDATE messages SET counts_for = 'player:' || author_id"));
		// Not worked out from messages, or deleting them would get around the limit.
		bOk = bOk && Db.Execute(TEXT("CREATE TABLE recent_posts(id INTEGER PRIMARY KEY, counts_for TEXT NOT NULL, posted_at INTEGER NOT NULL)"));
	}
	if (Version < 4)
	{
		bOk = bOk && Db.Execute(TEXT("ALTER TABLE players ADD COLUMN group_key TEXT NOT NULL DEFAULT ''"));
		bOk = bOk && Db.Execute(TEXT("ALTER TABLE players ADD COLUMN leads INTEGER NOT NULL DEFAULT 0"));
		bOk = bOk && Db.Execute(TEXT("CREATE TABLE rights(system_id INTEGER NOT NULL, player_id INTEGER NOT NULL, rights INTEGER NOT NULL, PRIMARY KEY(system_id, player_id)) WITHOUT ROWID"));
	}
	if (Version < 5)
	{
		// Each group starts with another color than the last, and none with the server's.
		bOk = bOk && Db.Execute(TEXT("ALTER TABLE systems ADD COLUMN color INTEGER NOT NULL DEFAULT 0"));
		bOk = bOk && Run(TEXT("UPDATE systems SET color = 1 + (id - 2) % ? WHERE id > 1"), int32(bbs::kGlowCount - 1));
	}
	if (Version < 6)
	{
		bOk = bOk && Db.Execute(TEXT("ALTER TABLE systems ADD COLUMN color2 INTEGER NOT NULL DEFAULT -1"));
		bOk = bOk && Db.Execute(TEXT("ALTER TABLE systems ADD COLUMN idle TEXT NOT NULL DEFAULT ''"));
		TArray<int64> Groups;
		Query(TEXT("SELECT id FROM systems WHERE id > 1"), [&Groups](const FSQLitePreparedStatement& Row) { Groups.Add(GetInt(Row, 0)); });
		for (const int64 Group : Groups)
		{
			bOk = bOk && Run(TEXT("UPDATE systems SET color2 = ? WHERE id = ?"), int32(bbs::StartColor2(Group)), Group);
		}
	}
	if (Version < 7)
	{
		static const TCHAR* Changes[] = {
			// Chosen on a terminal, and by the settings the last time they logged on.
			TEXT("ALTER TABLE players ADD COLUMN level INTEGER NOT NULL DEFAULT 0"),
			TEXT("ALTER TABLE players ADD COLUMN fixed_level INTEGER NOT NULL DEFAULT 0"),
			// Without the character, so that a new character is no way around a ban.
			TEXT("ALTER TABLE players ADD COLUMN account TEXT NOT NULL DEFAULT ''"),
			TEXT("CREATE INDEX players_account ON players(account)"),
			TEXT("CREATE TABLE sanctions(account TEXT PRIMARY KEY, muted_until INTEGER NOT NULL DEFAULT 0, banned_until INTEGER NOT NULL DEFAULT 0) WITHOUT ROWID"),
			TEXT("CREATE TABLE reports(id INTEGER PRIMARY KEY AUTOINCREMENT, kind INTEGER NOT NULL, target_id INTEGER NOT NULL, author_id INTEGER NOT NULL, author TEXT NOT NULL, "
				 "place TEXT NOT NULL, subject TEXT NOT NULL, body TEXT NOT NULL, reported_at INTEGER NOT NULL, closed_at INTEGER NOT NULL DEFAULT 0)"),
			TEXT("CREATE INDEX reports_target ON reports(kind, target_id)"),
			TEXT("CREATE TABLE reported_by(report_id INTEGER NOT NULL, player_id INTEGER NOT NULL, reported_at INTEGER NOT NULL, PRIMARY KEY(report_id, player_id)) WITHOUT ROWID"),
			TEXT("CREATE TABLE staff_log(id INTEGER PRIMARY KEY AUTOINCREMENT, at INTEGER NOT NULL, who TEXT NOT NULL, what TEXT NOT NULL)"),
			TEXT("ALTER TABLE systems ADD COLUMN idle_by INTEGER NOT NULL DEFAULT 0"),
			// Changed on a terminal, so the settings no longer decide about it.
			TEXT("ALTER TABLE boards ADD COLUMN edited INTEGER NOT NULL DEFAULT 0"),
		};
		for (const TCHAR* Sql : Changes)
		{
			bOk = bOk && Db.Execute(Sql);
		}
		bOk = bOk && Run(*FString::Printf(TEXT("UPDATE players SET account = %s"), AccountSql));
	}
	if (Version < 8)
	{
		static const TCHAR* Changes[] = {
			// Closed ones have no group, so that it can start another. The old one is kept apart.
			TEXT("ALTER TABLE systems ADD COLUMN closed_at INTEGER NOT NULL DEFAULT 0"),
			TEXT("ALTER TABLE systems ADD COLUMN closed_key TEXT NOT NULL DEFAULT ''"),
			TEXT("ALTER TABLE systems ADD COLUMN offered_to TEXT NOT NULL DEFAULT ''"),
			TEXT("ALTER TABLE systems ADD COLUMN offered_player INTEGER NOT NULL DEFAULT 0"),
			TEXT("ALTER TABLE systems ADD COLUMN leader_id INTEGER NOT NULL DEFAULT 0"),
			TEXT("UPDATE systems SET leader_id = IFNULL((SELECT id FROM players p WHERE p.group_key = systems.group_key AND p.leads = 1 ORDER BY p.last_seen DESC LIMIT 1), 0)"),
		};
		for (const TCHAR* Sql : Changes)
		{
			bOk = bOk && Db.Execute(Sql);
		}
	}
	if (Version < 9)
	{
		static const TCHAR* Changes[] = {
			TEXT("ALTER TABLE players ADD COLUMN silent INTEGER NOT NULL DEFAULT 0"),
			// The last mail and post there was when they logged off.
			TEXT("ALTER TABLE players ADD COLUMN seen_mail INTEGER NOT NULL DEFAULT 0"),
			TEXT("ALTER TABLE players ADD COLUMN seen_post INTEGER NOT NULL DEFAULT 0"),
			TEXT("UPDATE players SET seen_post = (SELECT IFNULL(MAX(id), 0) FROM messages)"),
		};
		for (const TCHAR* Sql : Changes)
		{
			bOk = bOk && Db.Execute(Sql);
		}
	}
	if (Version < 10)
	{
		bOk = bOk && Db.Execute(TEXT("CREATE TABLE offers(id INTEGER PRIMARY KEY AUTOINCREMENT, player_id INTEGER NOT NULL, wanted INTEGER NOT NULL, item TEXT NOT NULL, price TEXT NOT NULL, "
									 "posted_at INTEGER NOT NULL, ends_at INTEGER NOT NULL)"));
		bOk = bOk && Db.Execute(TEXT("CREATE INDEX offers_player ON offers(player_id)"));
	}
	if (Version < 11)
	{
		static const TCHAR* Changes[] = {
			TEXT("CREATE TABLE polls(message_id INTEGER PRIMARY KEY, ends_at INTEGER NOT NULL)"),
			TEXT("CREATE TABLE poll_choices(message_id INTEGER NOT NULL, choice INTEGER NOT NULL, text TEXT NOT NULL, PRIMARY KEY(message_id, choice)) WITHOUT ROWID"),
			TEXT("CREATE TABLE poll_votes(message_id INTEGER NOT NULL, account TEXT NOT NULL, choice INTEGER NOT NULL, PRIMARY KEY(message_id, account)) WITHOUT ROWID"),
			// However the message goes.
			TEXT("CREATE TRIGGER poll_gone AFTER DELETE ON messages BEGIN DELETE FROM polls WHERE message_id = OLD.id; DELETE FROM poll_choices WHERE message_id = OLD.id; "
				 "DELETE FROM poll_votes WHERE message_id = OLD.id; END"),
		};
		for (const TCHAR* Sql : Changes)
		{
			bOk = bOk && Db.Execute(Sql);
		}
	}
	if (Version < 12)
	{
		static const TCHAR* Changes[] = {
			TEXT("CREATE TABLE events(id INTEGER PRIMARY KEY AUTOINCREMENT, system_id INTEGER NOT NULL, player_id INTEGER NOT NULL, title TEXT NOT NULL, place TEXT NOT NULL, starts_at INTEGER NOT NULL)"),
			TEXT("CREATE INDEX events_system ON events(system_id, starts_at)"),
			TEXT("CREATE TABLE coming(event_id INTEGER NOT NULL, player_id INTEGER NOT NULL, PRIMARY KEY(event_id, player_id)) WITHOUT ROWID"),
			TEXT("CREATE INDEX coming_player ON coming(player_id)"),
			TEXT("CREATE TRIGGER event_gone AFTER DELETE ON events BEGIN DELETE FROM coming WHERE event_id = OLD.id; END"),
			TEXT("CREATE TRIGGER system_gone AFTER DELETE ON systems BEGIN DELETE FROM events WHERE system_id = OLD.id; END"),
		};
		for (const TCHAR* Sql : Changes)
		{
			bOk = bOk && Db.Execute(Sql);
		}
		bOk = bOk && Db.SetUserVersion(SchemaVersion);
	}
	if (Version < 13)
	{
		static const TCHAR* Changes[] = {
			TEXT("CREATE TABLE group_log(group_key TEXT NOT NULL, day INTEGER NOT NULL, kind INTEGER NOT NULL, text TEXT NOT NULL, times INTEGER NOT NULL, PRIMARY KEY(group_key, day, kind, text)) WITHOUT ROWID"),
			TEXT("ALTER TABLE boards ADD COLUMN members_only INTEGER NOT NULL DEFAULT 0"),
			// The board for the reports. 0 if it isn't made yet. If it is gone, the group wants no reports.
			TEXT("ALTER TABLE systems ADD COLUMN log_board INTEGER NOT NULL DEFAULT 0"),
			// The last day that had a report.
			TEXT("ALTER TABLE systems ADD COLUMN log_day INTEGER NOT NULL DEFAULT 0"),
		};
		for (const TCHAR* Sql : Changes)
		{
			bOk = bOk && Db.Execute(Sql);
		}
		bOk = bOk && Db.SetUserVersion(SchemaVersion);
	}
	if (Version < 14)
	{
		// The first message of the conversation. 0 is this one.
		bOk = bOk && Db.Execute(TEXT("ALTER TABLE messages ADD COLUMN thread INTEGER NOT NULL DEFAULT 0"));
		// Answers from before are known by their subject.
		bOk = bOk && Db.Execute(TEXT("UPDATE messages SET thread = IFNULL((SELECT MAX(o.id) FROM messages o WHERE o.board_id = messages.board_id AND o.id < messages.id AND o.subject = substr(messages.subject, 5)), 0) "
									 "WHERE subject LIKE 'Re: %'"));
		bOk = bOk && Db.SetUserVersion(SchemaVersion);
	}
	if (Version < 15)
	{
		bOk = bOk && Db.Execute(TEXT("CREATE TABLE announcements(id INTEGER PRIMARY KEY AUTOINCREMENT, player_id INTEGER NOT NULL, text TEXT NOT NULL, posted_at INTEGER NOT NULL, ends_at INTEGER NOT NULL)"));
		bOk = bOk && Db.Execute(TEXT("ALTER TABLE players ADD COLUMN seen_announcement INTEGER NOT NULL DEFAULT 0"));
		bOk = bOk && Db.SetUserVersion(SchemaVersion);
	}
	if (Version < 16)
	{
		bOk = bOk && Db.Execute(TEXT("ALTER TABLE players ADD COLUMN language TEXT NOT NULL DEFAULT ''"));
		bOk = bOk && Db.SetUserVersion(SchemaVersion);
	}
	if (Version < 17)
	{
		// In minutes from UTC.
		bOk = bOk && Db.Execute(TEXT("ALTER TABLE players ADD COLUMN time_zone INTEGER NOT NULL DEFAULT 0"));
		// They chose one, or chose not to.
		bOk = bOk && Db.Execute(TEXT("ALTER TABLE players ADD COLUMN zone_asked INTEGER NOT NULL DEFAULT 0"));
		bOk = bOk && Db.SetUserVersion(SchemaVersion);
	}
	bOk = bOk && Run(TEXT("DELETE FROM announcements WHERE ends_at <= ?"), Now());
	bOk = bOk && Run(TEXT("DELETE FROM events WHERE starts_at <= ?"), Now() - int64(bbs::kEventShown));
	bOk = bOk && Run(TEXT("DELETE FROM offers WHERE ends_at <= ?"), Now());
	// What is kept about players isn't kept for longer than it is needed.
	bOk = bOk && Run(TEXT("DELETE FROM sanctions WHERE muted_until <= ? AND banned_until <= ?"), Now(), Now());
	bOk = bOk && Run(TEXT("DELETE FROM reports WHERE closed_at > 0 AND closed_at < ?"), Now() - 90 * 86400);
	bOk = bOk && Run(TEXT("DELETE FROM reported_by WHERE report_id NOT IN (SELECT id FROM reports)"));
	bOk = bOk && Run(TEXT("UPDATE systems SET name = IFNULL(?, '') WHERE id = 1"), SystemName);
	// A board that is no longer in the settings is hidden, not deleted.
	bOk = bOk && Run(TEXT("UPDATE boards SET position = -1 WHERE system_id = 1 AND edited = 0"));
	for (int32 i = 0; i < Boards.Num(); ++i)
	{
		const FBbsBoardSettings& B = Boards[i];
		if (B.Tag.IsEmpty())
		{
			UE_LOG(LogHeyoteBBS, Warning, TEXT("Board \"%s\" has no tag, so it was left out."), *B.Name);
			continue;
		}
		bOk = bOk && Run(TEXT("INSERT INTO boards(tag, name, description, read_only, position, shared) VALUES(?, ?, IFNULL(?, ''), ?, ?, ?) "
							  "ON CONFLICT(tag) DO UPDATE SET name = excluded.name, description = excluded.description, read_only = excluded.read_only, position = excluded.position, shared = excluded.shared WHERE edited = 0"),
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

int64 FBbsStore::Login(const FString& Identity, const FString& Name, int32 FixedLevel)
{
	int64 Id = 0;
	const auto GetId = [&Id](const FSQLitePreparedStatement& Row) { Id = GetInt(Row, 0); };
	// Not INSERT ... ON CONFLICT, which uses up a player number every time.
	if (Query(TEXT("UPDATE players SET name = ?, last_seen = ? WHERE identity = ? RETURNING id"), GetId, Name, Now(), Identity) && Id == 0)
	{
		Query(TEXT("INSERT INTO players(identity, name, last_seen, seen_post) SELECT ?, ?, ?, IFNULL(MAX(id), 0) FROM messages RETURNING id"), GetId, Identity, Name, Now());
	}
	Run(*FString::Printf(TEXT("UPDATE players SET fixed_level = ?, account = %s WHERE id = ?"), AccountSql), FixedLevel, Id);
	return Id;
}

int64 FBbsStore::FindPlayer(const FString& Identity)
{
	int64 Id = 0;
	Query(TEXT("SELECT id FROM players WHERE identity = ?"), [&Id](const FSQLitePreparedStatement& Row) { Id = GetInt(Row, 0); }, Identity);
	return Id;
}

int32 FBbsStore::NewMail(int64 PlayerId)
{
	return static_cast<int32>(Count(TEXT("SELECT COUNT(*) FROM players p JOIN mail m ON m.to_id = p.id AND m.id > p.seen_mail AND m.is_read = 0 WHERE p.id = ?"), PlayerId));
}

int32 FBbsStore::NewPosts(int64 PlayerId, int64 SystemId)
{
	int64 Found = 0;
	Query(TEXT("SELECT COUNT(*) FROM players p JOIN boards b ON b.system_id = ? AND b.position >= 0 JOIN messages m ON m.board_id = b.id AND m.id > p.seen_post "
			   "WHERE p.id = ? AND m.author_id NOT IN (SELECT other_id FROM blocks WHERE player_id = p.id) "
			   "AND NOT EXISTS (SELECT 1 FROM message_reads r WHERE r.player_id = p.id AND r.message_id = m.id)"),
		  [&Found](const FSQLitePreparedStatement& Row) { Found = GetInt(Row, 0); }, SystemId, PlayerId);
	return static_cast<int32>(Found);
}

void FBbsStore::MarkSeen(int64 PlayerId, bool bMail, bool bPosts)
{
	if (bMail)
	{
		Run(TEXT("UPDATE players SET seen_mail = (SELECT IFNULL(MAX(id), 0) FROM mail) WHERE id = ?"), PlayerId);
	}
	if (bPosts)
	{
		Run(TEXT("UPDATE players SET seen_post = (SELECT IFNULL(MAX(id), 0) FROM messages) WHERE id = ?"), PlayerId);
	}
}

std::optional<bbs::Poll> FBbsStore::GetPoll(int64_t UserId, int64_t MessageId)
{
	std::optional<bbs::Poll> Out;
	Query(TEXT("SELECT p.ends_at, p.ends_at <= ?, IFNULL((SELECT v.choice FROM poll_votes v JOIN players a ON a.account = v.account WHERE v.message_id = p.message_id AND a.id = ?), -1) FROM polls p WHERE p.message_id = ?"),
		  [&Out](const FSQLitePreparedStatement& Row) {
			  Out.emplace();
			  Out->EndsAt = GetInt(Row, 0);
			  Out->Ended = GetInt(Row, 1) != 0;
			  Out->Mine = static_cast<int>(GetInt(Row, 2));
		  },
		  Now(), int64(UserId), int64(MessageId));
	if (Out)
	{
		Query(TEXT("SELECT c.text, COUNT(v.account) FROM poll_choices c LEFT JOIN poll_votes v ON v.message_id = c.message_id AND v.choice = c.choice WHERE c.message_id = ? GROUP BY c.choice ORDER BY c.choice"),
			  [&Out](const FSQLitePreparedStatement& Row) { Out->Choices.push_back({GetText(Row, 0), static_cast<int>(GetInt(Row, 1))}); }, int64(MessageId));
	}
	return Out;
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
	M.Kept = GetInt(Row, 6) != 0;
	return M;
}

std::vector<bbs::Message> FBbsStore::Search(int64_t UserId, const std::vector<int64_t>& Boards, const std::string& Text)
{
	std::vector<bbs::Message> Out;
	const auto Add = [&Out](const FSQLitePreparedStatement& Row) {
		Out.push_back(GetMessageRow(Row));
		Out.back().BoardId = GetInt(Row, 7);
	};
	const FString Words = ToFString(Text);
	if (Boards.empty())
	{
		Query(TEXT("SELECT m.id, m.from_id, p.name, m.subject, m.sent_at, m.is_read = 0, m.saved, 0 FROM mail m JOIN players p ON p.id = m.from_id WHERE m.to_id = ?1 "
				   "AND (instr(lower(m.subject), lower(?2)) > 0 OR instr(lower(m.body), lower(?2)) > 0 OR instr(lower(p.name), lower(?2)) > 0) ORDER BY m.id DESC LIMIT ?3"),
			  Add, int64(UserId), Words, int32(bbs::kMaxFound));
		return Out;
	}
	// Only numbers, so it is safe in the SQL.
	FString List;
	for (const int64_t Id : Boards)
	{
		List += FString::Printf(TEXT("%s%lld"), List.IsEmpty() ? TEXT("") : TEXT(","), static_cast<long long>(Id));
	}
	Query(*FString::Printf(TEXT("SELECT m.id, m.author_id, p.name, m.subject, m.posted_at, r.message_id IS NULL, m.pinned, m.board_id FROM messages m JOIN players p ON p.id = m.author_id "
								"LEFT JOIN message_reads r ON r.message_id = m.id AND r.player_id = ?1 "
								"WHERE m.board_id IN (%s) AND m.author_id NOT IN (SELECT other_id FROM blocks WHERE player_id = ?1) "
								"AND (instr(lower(m.subject), lower(?2)) > 0 OR instr(lower(m.body), lower(?2)) > 0 OR instr(lower(p.name), lower(?2)) > 0) ORDER BY m.id DESC LIMIT ?3"), *List),
		  Add, int64(UserId), Words, int32(bbs::kMaxFound));
	return Out;
}

std::vector<bbs::Message> FBbsStore::OpenPolls(int64_t UserId, int64_t InBoardId)
{
	std::vector<bbs::Message> Out;
	Query(TEXT("SELECT m.id, m.subject FROM polls p JOIN messages m ON m.id = p.message_id WHERE m.board_id = ? AND p.ends_at > ? AND m.author_id NOT IN (SELECT other_id FROM blocks WHERE player_id = ?) "
			   "AND NOT EXISTS(SELECT 1 FROM poll_votes v JOIN players a ON a.account = v.account WHERE v.message_id = p.message_id AND a.id = ?) ORDER BY m.id DESC"),
		  [&Out](const FSQLitePreparedStatement& Row) {
			  bbs::Message& M = Out.emplace_back();
			  M.Id = GetInt(Row, 0);
			  M.Subject = GetText(Row, 1);
		  },
		  int64(InBoardId), Now(), int64(UserId), int64(UserId));
	return Out;
}

bool FBbsStore::Vote(int64_t UserId, int64_t MessageId, int Choice)
{
	bool bVoted = false;
	Query(TEXT("INSERT OR REPLACE INTO poll_votes(message_id, account, choice) SELECT c.message_id, a.account, c.choice FROM poll_choices c JOIN polls p ON p.message_id = c.message_id JOIN players a ON a.id = ? "
			   "WHERE c.message_id = ? AND c.choice = ? AND p.ends_at > ? RETURNING choice"),
		  [&bVoted](const FSQLitePreparedStatement&) { bVoted = true; }, int64(UserId), int64(MessageId), int32(Choice), Now());
	return bVoted;
}

std::vector<bbs::Announcement> FBbsStore::Announcements()
{
	std::vector<bbs::Announcement> Out;
	// Whoever wrote it may have been forgotten since. It is the server's, so it stays.
	Query(TEXT("SELECT a.id, a.player_id, IFNULL(p.name, ''), a.text, a.posted_at, a.ends_at FROM announcements a LEFT JOIN players p ON p.id = a.player_id WHERE a.ends_at > ? ORDER BY a.id DESC"),
		  [&Out](const FSQLitePreparedStatement& Row) { Out.push_back(bbs::Announcement{GetInt(Row, 0), bbs::User{GetInt(Row, 1), GetText(Row, 2)}, GetText(Row, 3), GetInt(Row, 4), GetInt(Row, 5)}); }, Now());
	return Out;
}

bool FBbsStore::Announce(int64_t UserId, const std::string& Text)
{
	Run(TEXT("DELETE FROM announcements WHERE ends_at <= ?"), Now());
	return !Text.empty() && Run(TEXT("INSERT INTO announcements(player_id, text, posted_at, ends_at) VALUES(?, ?, ?, ?)"), int64(UserId), ToFString(Text), Now(), Now() + int64(Limits.AnnouncementDays) * 86400);
}

bool FBbsStore::DeleteAnnouncement(int64_t Id)
{
	return Run(TEXT("DELETE FROM announcements WHERE id = ?"), int64(Id));
}

int64_t FBbsStore::SeenAnnouncement(int64_t UserId)
{
	return Count(TEXT("SELECT seen_announcement FROM players WHERE id = ?"), UserId);
}

void FBbsStore::SetSeenAnnouncement(int64_t UserId, int64_t Id)
{
	Run(TEXT("UPDATE players SET seen_announcement = MAX(seen_announcement, ?) WHERE id = ?"), int64(Id), int64(UserId));
}

FString FBbsStore::NewAnnouncement(int64 PlayerId)
{
	FString Out;
	Query(TEXT("SELECT a.text FROM announcements a LEFT JOIN players p ON p.id = ? WHERE a.ends_at > ? AND a.id > IFNULL(p.seen_announcement, 0) ORDER BY a.id DESC LIMIT 1"),
		  [&Out](const FSQLitePreparedStatement& Row) { Row.GetColumnValueByIndex(0, Out); }, PlayerId, Now());
	return Out;
}

bool FBbsStore::HasGroupLog()
{
	return Count(TEXT("SELECT EXISTS(SELECT 1 FROM group_log) OR EXISTS(SELECT 1 FROM systems WHERE log_board <> ?)"), 0) != 0;
}

bool FBbsStore::LogReports(int64_t SystemId)
{
	return Count(TEXT("SELECT COUNT(*) FROM systems s WHERE s.id = ? AND (s.log_board = 0 OR EXISTS(SELECT 1 FROM boards b WHERE b.id = s.log_board))"), SystemId) != 0;
}

void FBbsStore::SetLogReports(int64_t SystemId, bool bOn)
{
	// The board that is there already goes on being used. What was posted stays.
	Run(bOn ? TEXT("UPDATE systems SET log_board = IFNULL((SELECT MAX(id) FROM boards WHERE system_id = systems.id AND members_only = 1), 0) WHERE id = ?") : TEXT("UPDATE systems SET log_board = -1 WHERE id = ?"), int64(SystemId));
}

bool FBbsStore::AddLog(const FString& GroupKey, const bbs::GroupLine& Line, int64 When)
{
	if (GroupKey.IsEmpty() || Line.Text.empty())
	{
		return false;
	}
	const FString Text = ToFString(Line.Text).Left(200);
	const int32 Kind = static_cast<int32>(Line.Kind);
	int64 Day = FMath::Min(When, Now()) / 86400;
	// Too late for that day's report, so it goes into the next.
	Query(TEXT("SELECT log_day FROM systems WHERE group_key = ?"), [&Day](const FSQLitePreparedStatement& Row) { Day = FMath::Max(Day, GetInt(Row, 0) + 1); }, GroupKey);
	int64 Known = 0;
	int64 Lines = 0;
	Query(TEXT("SELECT COUNT(*), IFNULL(SUM(kind = ? AND text = ?), 0) FROM group_log WHERE group_key = ? AND day = ?"),
		  [&](const FSQLitePreparedStatement& Row) {
			  Lines = GetInt(Row, 0);
			  Known = GetInt(Row, 1);
		  },
		  Kind, Text, GroupKey, Day);
	// No more than this many different ones are kept for a day. The rest are only counted.
	const bool bFull = Known == 0 && Lines >= 300;
	return Run(TEXT("INSERT INTO group_log(group_key, day, kind, text, times) VALUES(?, ?, ?, IFNULL(?, ''), ?) ON CONFLICT(group_key, day, kind, text) DO UPDATE SET times = times + excluded.times"),
			   GroupKey, Day, Kind, bFull ? FString() : Text, int32(Line.Times));
}

int32 FBbsStore::WriteLogReports(int64 Today, int32 MaxLength)
{
	struct FDay
	{
		FString Group;
		int64 Day = 0;
	};
	TArray<FDay> Days;
	Query(TEXT("SELECT DISTINCT group_key, day FROM group_log WHERE day < ? ORDER BY day, group_key"),
		  [&Days](const FSQLitePreparedStatement& Row) {
			  FDay& Day = Days.AddDefaulted_GetRef();
			  Row.GetColumnValueByIndex(0, Day.Group);
			  Day.Day = GetInt(Row, 1);
		  },
		  Today);
	int32 Posts = 0;
	for (const FDay& Day : Days)
	{
		const std::string Key = ToUtf8(Day.Group);
		// A group without a board has nowhere to read it.
		if (const auto System = SystemOfGroup(Key); System && LogReports(System->Id))
		{
			int64 Board = Count(TEXT("SELECT log_board FROM systems WHERE id = ?"), System->Id);
			if (Board == 0)
			{
				Board = AddBoard(System->Id, "Tribe log");
				// If it can't be made private, there is no report.
				if (Board == 0 || !Run(TEXT("UPDATE boards SET members_only = 1, read_only = 1 WHERE id = ?"), Board) || !Run(TEXT("UPDATE systems SET log_board = ? WHERE id = ?"), Board, int64(System->Id)))
				{
					continue;
				}
			}
			std::vector<bbs::GroupLine> Lines;
			Query(TEXT("SELECT kind, text, times FROM group_log WHERE group_key = ? AND day = ?"),
				  [&Lines](const FSQLitePreparedStatement& Row) { Lines.push_back(bbs::GroupLine{static_cast<bbs::LogKind>(FMath::Clamp<int64>(GetInt(Row, 0), 0, 3)), GetText(Row, 1), static_cast<int>(GetInt(Row, 2))}); },
				  Day.Group, Day.Day);
			const std::string Subject = "What happened on " + ToUtf8(FDateTime::FromUnixTimestamp(Day.Day * 86400).ToString(TEXT("%Y-%m-%d")));
			if (!Post(Login(TEXT("heyotebbs:log"), TEXT("The log")), Board, Subject, bbs::WriteLogReport(MoveTemp(Lines), static_cast<size_t>(FMath::Max(MaxLength, 100))), Key))
			{
				continue;
			}
			++Posts;
			Run(TEXT("UPDATE systems SET log_day = ? WHERE id = ?"), Day.Day, int64(System->Id));
		}
		Run(TEXT("DELETE FROM group_log WHERE group_key = ? AND day = ?"), Day.Group, Day.Day);
	}
	return Posts;
}

std::vector<bbs::Event> FBbsStore::Events(int64_t UserId, const std::vector<int64_t>& Systems)
{
	// Only numbers, so it is safe in the SQL.
	FString List;
	for (const int64_t Id : Systems)
	{
		List += FString::Printf(TEXT("%s%lld"), List.IsEmpty() ? TEXT("") : TEXT(","), static_cast<long long>(Id));
	}
	std::vector<bbs::Event> Out;
	Query(*FString::Printf(TEXT("SELECT e.id, e.system_id, s.name, p.id, p.name, e.title, e.place, e.starts_at, (SELECT COUNT(*) FROM coming c WHERE c.event_id = e.id), "
								"EXISTS(SELECT 1 FROM coming c WHERE c.event_id = e.id AND c.player_id = ?) FROM events e JOIN systems s ON s.id = e.system_id AND s.closed_at = 0 "
								"JOIN players p ON p.id = e.player_id WHERE e.system_id IN (%s) AND e.starts_at > ? AND p.id NOT IN (SELECT other_id FROM blocks WHERE player_id = ?) ORDER BY e.starts_at, e.id LIMIT 500"), *List),
		  [&Out](const FSQLitePreparedStatement& Row) {
			  bbs::Event E;
			  E.Id = GetInt(Row, 0);
			  E.SystemId = GetInt(Row, 1);
			  E.SystemName = GetText(Row, 2);
			  E.By = bbs::User{GetInt(Row, 3), GetText(Row, 4)};
			  E.Title = GetText(Row, 5);
			  E.Place = GetText(Row, 6);
			  E.StartsAt = GetInt(Row, 7);
			  E.Coming = static_cast<int>(GetInt(Row, 8));
			  E.Mine = GetInt(Row, 9) != 0;
			  Out.push_back(std::move(E));
		  },
		  int64(UserId), Now() - int64(bbs::kEventShown), int64(UserId));
	return Out;
}

bool FBbsStore::AddEvent(int64_t UserId, int64_t SystemId, const std::string& Title, const std::string& Place, int64_t StartsAt)
{
	Run(TEXT("DELETE FROM events WHERE starts_at <= ?"), Now() - int64(bbs::kEventShown));
	if (Title.empty() || Count(TEXT("SELECT COUNT(*) FROM events WHERE system_id = ?"), SystemId) >= Limits.EventsPerCalendar)
	{
		return false;
	}
	int64 Id = 0;
	Query(TEXT("INSERT INTO events(system_id, player_id, title, place, starts_at) VALUES(?, ?, ?, IFNULL(?, ''), ?) RETURNING id"), [&Id](const FSQLitePreparedStatement& Row) { Id = GetInt(Row, 0); },
		  int64(SystemId), int64(UserId), ToFString(Title), ToFString(Place), int64(StartsAt));
	return Id != 0 && SetComing(UserId, Id, true);
}

bool FBbsStore::DeleteEvent(int64_t EventId)
{
	return Run(TEXT("DELETE FROM events WHERE id = ?"), int64(EventId));
}

bool FBbsStore::SetComing(int64_t UserId, int64_t EventId, bool bComing)
{
	if (Count(TEXT("SELECT COUNT(*) FROM events WHERE id = ?"), EventId) == 0)
	{
		return false;
	}
	return Run(bComing ? TEXT("INSERT OR IGNORE INTO coming(event_id, player_id) VALUES(?, ?)") : TEXT("DELETE FROM coming WHERE event_id = ? AND player_id = ?"), int64(EventId), int64(UserId));
}

std::vector<bbs::User> FBbsStore::Coming(int64_t EventId)
{
	std::vector<bbs::User> Out;
	Query(TEXT("SELECT p.id, p.name FROM coming c JOIN players p ON p.id = c.player_id WHERE c.event_id = ? ORDER BY p.name COLLATE NOCASE, p.id"),
		  [&Out](const FSQLitePreparedStatement& Row) { Out.push_back(bbs::User{GetInt(Row, 0), GetText(Row, 1)}); }, int64(EventId));
	return Out;
}

FString FBbsStore::SoonEvent(int64 PlayerId)
{
	FString Out;
	Query(TEXT("SELECT e.title FROM coming c JOIN events e ON e.id = c.event_id JOIN systems s ON s.id = e.system_id AND s.closed_at = 0 JOIN players p ON p.id = c.player_id "
			   "WHERE c.player_id = ? AND e.starts_at > ? AND e.starts_at <= ? AND (s.id = 1 OR s.visitors > 0 OR s.group_key = p.group_key) ORDER BY e.starts_at, e.id LIMIT 1"),
		  [&Out](const FSQLitePreparedStatement& Row) { Row.GetColumnValueByIndex(0, Out); }, PlayerId, Now(), Now() + int64(bbs::kEventSoon));
	return Out;
}

std::vector<bbs::Offer> FBbsStore::Offers(int64_t UserId)
{
	std::vector<bbs::Offer> Out;
	Query(TEXT("SELECT o.id, p.id, p.name, o.wanted, o.item, o.price, o.posted_at, o.ends_at FROM offers o JOIN players p ON p.id = o.player_id "
			   "WHERE o.ends_at > ? AND p.id NOT IN (SELECT other_id FROM blocks WHERE player_id = ?) ORDER BY o.id DESC LIMIT 1000"),
		  [&Out](const FSQLitePreparedStatement& Row) {
			  bbs::Offer O;
			  O.Id = GetInt(Row, 0);
			  O.By = bbs::User{GetInt(Row, 1), GetText(Row, 2)};
			  O.Wanted = GetInt(Row, 3) != 0;
			  O.Item = GetText(Row, 4);
			  O.Price = GetText(Row, 5);
			  O.PostedAt = GetInt(Row, 6);
			  O.EndsAt = GetInt(Row, 7);
			  Out.push_back(std::move(O));
		  },
		  Now(), int64(UserId));
	return Out;
}

bool FBbsStore::AddOffer(int64_t UserId, bool bWanted, const std::string& Item, const std::string& Price)
{
	Run(TEXT("DELETE FROM offers WHERE ends_at <= ?"), Now());
	// All characters of an account together.
	if (Item.empty() || Count(TEXT("SELECT COUNT(*) FROM offers WHERE player_id IN (SELECT id FROM players WHERE account = (SELECT account FROM players WHERE id = ?))"), UserId) >= Limits.OffersPerPlayer)
	{
		return false;
	}
	return Run(TEXT("INSERT INTO offers(player_id, wanted, item, price, posted_at, ends_at) VALUES(?, ?, ?, IFNULL(?, ''), ?, ?)"), int64(UserId), int32(bWanted), ToFString(Item), ToFString(Price), Now(),
			   Now() + int64(Limits.OfferDays) * 86400);
}

bool FBbsStore::DeleteOffer(int64_t OfferId)
{
	return Run(TEXT("DELETE FROM offers WHERE id = ?"), int64(OfferId));
}

int FBbsStore::TimeZone(int64_t UserId)
{
	return static_cast<int>(Count(TEXT("SELECT time_zone FROM players WHERE id = ?"), UserId));
}

void FBbsStore::SetTimeZone(int64_t UserId, int Minutes)
{
	Run(TEXT("UPDATE players SET time_zone = ?, zone_asked = 1 WHERE id = ?"), int32(Minutes), int64(UserId));
}

bool FBbsStore::ZoneAsked(int64_t UserId)
{
	return Count(TEXT("SELECT zone_asked FROM players WHERE id = ?"), UserId) != 0;
}

void FBbsStore::SetZoneAsked(int64_t UserId)
{
	Run(TEXT("UPDATE players SET zone_asked = 1 WHERE id = ?"), int64(UserId));
}

std::string FBbsStore::Language(int64_t UserId)
{
	std::string Out;
	Query(TEXT("SELECT language FROM players WHERE id = ?"), [&Out](const FSQLitePreparedStatement& Row) { Out = GetText(Row, 0); }, int64(UserId));
	return Out;
}

void FBbsStore::SetLanguage(int64_t UserId, const std::string& Code)
{
	Run(TEXT("UPDATE players SET language = IFNULL(?, '') WHERE id = ?"), ToFString(Code), int64(UserId));
}

bool FBbsStore::IsSilent(int64_t UserId)
{
	return Count(TEXT("SELECT silent FROM players WHERE id = ?"), UserId) != 0;
}

void FBbsStore::SetSilent(int64_t UserId, bool bSilent)
{
	Run(TEXT("UPDATE players SET silent = ? WHERE id = ?"), int32(bSilent), int64(UserId));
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
	bOk = bOk && Run(TEXT("DELETE FROM rights WHERE player_id = ?"), PlayerId);
	bOk = bOk && Run(TEXT("DELETE FROM poll_votes WHERE account = (SELECT account FROM players WHERE id = ?)"), PlayerId);
	bOk = bOk && Run(TEXT("DELETE FROM offers WHERE player_id = ?"), PlayerId);
	bOk = bOk && Run(TEXT("DELETE FROM events WHERE player_id = ?"), PlayerId);
	bOk = bOk && Run(TEXT("DELETE FROM coming WHERE player_id = ?"), PlayerId);
	bOk = bOk && Run(TEXT("UPDATE systems SET idle = '', idle_by = 0 WHERE idle_by = ?"), PlayerId);
	bOk = bOk && Run(TEXT("UPDATE systems SET leader_id = 0 WHERE leader_id = ?"), PlayerId);
	bOk = bOk && Run(TEXT("UPDATE systems SET offered_player = 0 WHERE offered_player = ?"), PlayerId);
	++SystemsVersion;
	bOk = bOk && Run(TEXT("DELETE FROM reports WHERE author_id = ?"), PlayerId);
	bOk = bOk && Run(TEXT("DELETE FROM reported_by WHERE player_id = ? OR report_id NOT IN (SELECT id FROM reports)"), PlayerId);
	// A ban or mute stays until it ends, or being forgotten would be a way around it.
	bOk = bOk && Run(TEXT("DELETE FROM players WHERE id = ?"), PlayerId);
	return Db.Execute(bOk ? TEXT("COMMIT") : TEXT("ROLLBACK")) && bOk;
}

std::vector<bbs::Board> FBbsStore::Boards(int64_t UserId, int64_t SystemId)
{
	std::vector<bbs::Board> Out;
	// The system's own boards come before those it carries.
	Query(TEXT("SELECT b.id, b.tag, b.name, b.description, b.read_only, COUNT(m.id), COUNT(m.id) - COUNT(r.message_id), b.system_id, s.name, b.shared, b.members_only FROM boards b "
			   "JOIN systems s ON s.id = b.system_id "
			   "LEFT JOIN messages m ON m.board_id = b.id AND m.author_id NOT IN (SELECT other_id FROM blocks WHERE player_id = ?) "
			   "LEFT JOIN message_reads r ON r.message_id = m.id AND r.player_id = ? "
			   "WHERE b.position >= 0 AND s.closed_at = 0 AND (b.system_id = ? OR (b.shared = 1 AND b.id IN (SELECT board_id FROM carries WHERE system_id = ?))) "
			   // Nobody, who is 0, is for the list that its leader runs it with.
			   "AND (b.members_only = 0 OR ? = 0 OR s.group_key = (SELECT group_key FROM players WHERE id = ?)) "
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
			  B.MembersOnly = GetInt(Row, 10) != 0;
			  Out.push_back(std::move(B));
		  },
		  int64(UserId), int64(UserId), int64(SystemId), int64(SystemId), int64(UserId), int64(UserId), int64(SystemId));
	return Out;
}

static bbs::System GetSystemRow(const FSQLitePreparedStatement& Row)
{
	return bbs::System{GetInt(Row, 0), GetText(Row, 1), GetText(Row, 2), static_cast<bbs::Visitors>(FMath::Clamp<int64>(GetInt(Row, 3), 0, 2)), static_cast<int>(GetInt(Row, 4)), static_cast<int>(GetInt(Row, 5)), GetText(Row, 6), GetInt(Row, 7)};
}

std::vector<bbs::System> FBbsStore::Systems()
{
	std::vector<bbs::System> Out;
	Query(TEXT("SELECT id, name, IFNULL(group_key, ''), visitors, color, color2, idle, idle_by FROM systems WHERE closed_at = 0 ORDER BY id"), [&Out](const FSQLitePreparedStatement& Row) { Out.push_back(GetSystemRow(Row)); });
	return Out;
}

std::optional<bbs::System> FBbsStore::GetSystem(int64_t SystemId)
{
	std::optional<bbs::System> Out;
	Query(TEXT("SELECT id, name, IFNULL(group_key, ''), visitors, color, color2, idle, idle_by FROM systems WHERE closed_at = 0 AND id = ?"), [&Out](const FSQLitePreparedStatement& Row) { Out = GetSystemRow(Row); }, int64(SystemId));
	return Out;
}

std::optional<bbs::System> FBbsStore::SystemOfGroup(const std::string& GroupKey)
{
	std::optional<bbs::System> Out;
	Query(TEXT("SELECT id, name, group_key, visitors, color, color2, idle, idle_by FROM systems WHERE group_key = ?"), [&Out](const FSQLitePreparedStatement& Row) { Out = GetSystemRow(Row); }, ToFString(GroupKey));
	return Out;
}

bool FBbsStore::IsNameTaken(const FString& Name, int64 ExceptSystemId)
{
	int64 Count = 0;
	Query(TEXT("SELECT COUNT(*) FROM systems WHERE name = ? COLLATE NOCASE AND id <> ? AND closed_at = 0"), [&Count](const FSQLitePreparedStatement& Row) { Count = GetInt(Row, 0); }, Name, ExceptSystemId);
	return Count > 0;
}

int64_t FBbsStore::CreateSystem(const std::string& GroupKey, const std::string& Name)
{
	int64 Id = 0;
	if (!GroupKey.empty() && !Name.empty() && !IsNameTaken(ToFString(Name), 0))
	{
		Query(TEXT("INSERT INTO systems(group_key, name) VALUES(?, ?) RETURNING id"), [&Id](const FSQLitePreparedStatement& Row) { Id = GetInt(Row, 0); }, ToFString(GroupKey), ToFString(Name));
		SetColors(Id, bbs::StartColor(Id), bbs::StartColor2(Id));
		NoteLeader(Id);
	}
	return Id;
}

void FBbsStore::SetColors(int64_t SystemId, int Color, int Color2)
{
	++SystemsVersion;
	Run(TEXT("UPDATE systems SET color = ?, color2 = ? WHERE id = ?"), int32(Color), int32(Color2), int64(SystemId));
}

void FBbsStore::SetIdle(int64_t SystemId, const std::string& Text, int64_t ByUser)
{
	++SystemsVersion;
	Run(TEXT("UPDATE systems SET idle = IFNULL(?, ''), idle_by = ? WHERE id = ?"), ToFString(Text), int64(ByUser), int64(SystemId));
}

bool FBbsStore::UpdateSystem(int64_t SystemId, const std::string& Name, bbs::Visitors Access)
{
	++SystemsVersion;
	return !Name.empty() && !IsNameTaken(ToFString(Name), SystemId) &&
		   Run(TEXT("UPDATE systems SET name = ?, visitors = ? WHERE id = ? AND id <> 1"), ToFString(Name), static_cast<int32>(Access), int64(SystemId));
}

int64_t FBbsStore::AddBoard(int64_t SystemId, const std::string& Name)
{
	int64 Id = 0;
	// Only the boards in the settings need a tag that means something.
	Query(TEXT("INSERT INTO boards(tag, name, description, read_only, position, edited, system_id) SELECT ?, ?, '', 0, IFNULL(MAX(position), -1) + 1, 1, ? FROM boards WHERE system_id = ? RETURNING id"),
		  [&Id](const FSQLitePreparedStatement& Row) { Id = GetInt(Row, 0); }, FGuid::NewGuid().ToString(EGuidFormats::Digits), ToFString(Name), int64(SystemId), int64(SystemId));
	return Id;
}

bool FBbsStore::UpdateBoard(int64_t InBoardId, bool bShared, bool bReadOnly)
{
	return Run(TEXT("UPDATE boards SET shared = (? AND members_only = 0), read_only = ?, edited = 1 WHERE id = ?"), int32(bShared), int32(bReadOnly), int64(InBoardId));
}

bool FBbsStore::DeleteBoardsWhere(const TCHAR* Condition, int64 Id)
{
	const FString Boards = FString::Printf(TEXT("(SELECT id FROM boards WHERE system_id <> 1 AND %s = ?)"), Condition);
	return Run(*(TEXT("DELETE FROM message_reads WHERE message_id IN (SELECT id FROM messages WHERE board_id IN ") + Boards + TEXT(")")), Id) &&
		   Run(*(TEXT("DELETE FROM messages WHERE board_id IN ") + Boards), Id) && Run(*(TEXT("DELETE FROM carries WHERE board_id IN ") + Boards), Id) &&
		   Run(*(TEXT("DELETE FROM boards WHERE id IN ") + Boards), Id);
}

bool FBbsStore::RenameBoard(int64_t InBoardId, const std::string& Name)
{
	return !Name.empty() && Run(TEXT("UPDATE boards SET name = ?, edited = 1 WHERE id = ?"), ToFString(Name), int64(InBoardId));
}

bool FBbsStore::DeleteBoard(int64_t InBoardId)
{
	bool bOk = Db.Execute(TEXT("BEGIN IMMEDIATE")) && DeleteBoardsWhere(TEXT("id"), InBoardId);
	// One of the server's own leaves an empty, hidden row, or the settings would bring it back.
	bOk = bOk && Run(TEXT("DELETE FROM message_reads WHERE message_id IN (SELECT id FROM messages WHERE board_id = ?)"), int64(InBoardId)) &&
		  Run(TEXT("DELETE FROM messages WHERE board_id = ?"), int64(InBoardId)) && Run(TEXT("DELETE FROM carries WHERE board_id = ?"), int64(InBoardId)) &&
		  Run(TEXT("UPDATE boards SET position = -1, edited = 1 WHERE id = ?"), int64(InBoardId));
	return Db.Execute(bOk ? TEXT("COMMIT") : TEXT("ROLLBACK")) && bOk;
}

bool FBbsStore::DeleteSystem(int64 SystemId)
{
	if (SystemId == bbs::kMainSystem || Count(TEXT("SELECT COUNT(*) FROM systems WHERE id = ?"), SystemId) == 0)
	{
		return false;
	}
	++SystemsVersion;
	const bool bOk = Db.Execute(TEXT("BEGIN IMMEDIATE")) && DeleteBoardsWhere(TEXT("system_id"), SystemId) &&
					 Run(TEXT("DELETE FROM carries WHERE system_id = ?"), SystemId) && Run(TEXT("DELETE FROM rights WHERE system_id = ?"), SystemId) &&
					 Run(TEXT("DELETE FROM systems WHERE id = ?"), SystemId);
	return Db.Execute(bOk ? TEXT("COMMIT") : TEXT("ROLLBACK")) && bOk;
}

std::vector<bbs::Board> FBbsStore::NetworkBoards(int64_t SystemId)
{
	std::vector<bbs::Board> Out;
	Query(TEXT("SELECT b.id, b.name, b.system_id, s.name, b.id IN (SELECT board_id FROM carries WHERE system_id = ?) FROM boards b JOIN systems s ON s.id = b.system_id "
			   "WHERE b.shared = 1 AND b.position >= 0 AND s.closed_at = 0 AND b.system_id <> ? ORDER BY b.system_id, b.position, b.id"),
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

void FBbsStore::SetGroup(int64_t UserId, const bbs::Group& InGroup)
{
	const FString Key = ToFString(InGroup.Key);
	Run(TEXT("UPDATE players SET group_key = IFNULL(?, ''), leads = ? WHERE id = ?"), Key, int32(InGroup.Leader), int64(UserId));
	if (InGroup.Leader && !InGroup.Key.empty())
	{
		Run(TEXT("UPDATE systems SET leader_id = ? WHERE group_key = ?"), int64(UserId), Key);
	}
	Run(TEXT("DELETE FROM rights WHERE player_id = ? AND system_id NOT IN (SELECT id FROM systems WHERE group_key = ?)"), int64(UserId), Key);
}

std::vector<bbs::Member> FBbsStore::Members(int64_t SystemId)
{
	std::vector<bbs::Member> Out;
	Query(TEXT("SELECT p.id, p.name, p.leads, IFNULL(r.rights, 0) FROM systems s JOIN players p ON p.group_key = s.group_key "
			   "LEFT JOIN rights r ON r.system_id = s.id AND r.player_id = p.id WHERE s.id = ? ORDER BY p.leads DESC, p.name COLLATE NOCASE, p.id"),
		  [&Out](const FSQLitePreparedStatement& Row) {
			  Out.push_back(bbs::Member{bbs::User{GetInt(Row, 0), GetText(Row, 1)}, GetInt(Row, 2) != 0, static_cast<int>(GetInt(Row, 3))});
		  },
		  int64(SystemId));
	return Out;
}

int FBbsStore::Rights(int64_t SystemId, int64_t UserId)
{
	int64 Out = 0;
	Query(TEXT("SELECT rights FROM rights WHERE system_id = ? AND player_id = ?"), [&Out](const FSQLitePreparedStatement& Row) { Out = GetInt(Row, 0); }, int64(SystemId), int64(UserId));
	return static_cast<int>(Out);
}

void FBbsStore::SetRights(int64_t SystemId, int64_t UserId, int InRights)
{
	// Only for a member, as far as is known now.
	Run(TEXT("INSERT OR REPLACE INTO rights(system_id, player_id, rights) SELECT s.id, p.id, ? FROM systems s JOIN players p ON p.group_key = s.group_key WHERE s.id = ? AND p.id = ?"),
		int32(InRights & bbs::right::All), int64(SystemId), int64(UserId));
}

std::vector<bbs::Message> FBbsStore::Messages(int64_t UserId, int64_t InBoardId)
{
	std::vector<bbs::Message> Out;
	Query(TEXT("SELECT id, author_id, name, subject, posted_at, unread, pinned, t FROM ("
			   "SELECT m.id, m.author_id, p.name, m.subject, m.posted_at, r.message_id IS NULL AS unread, m.pinned, IIF(m.thread = 0, m.id, m.thread) AS t FROM messages m JOIN players p ON p.id = m.author_id "
			   "LEFT JOIN message_reads r ON r.message_id = m.id AND r.player_id = ? "
			   "WHERE m.board_id = ? AND m.author_id NOT IN (SELECT other_id FROM blocks WHERE player_id = ?)) "
			   "ORDER BY MAX(pinned) OVER (PARTITION BY t) DESC, MAX(id) OVER (PARTITION BY t) DESC, id"),
		  [&Out](const FSQLitePreparedStatement& Row) {
			  Out.push_back(GetMessageRow(Row));
			  Out.back().Thread = GetInt(Row, 7);
		  }, int64(UserId), int64(InBoardId), int64(UserId));
	return Out;
}

std::optional<bbs::Message> FBbsStore::Read(int64_t UserId, int64_t MessageId)
{
	std::optional<bbs::Message> Out;
	Query(TEXT("SELECT m.id, m.author_id, p.name, m.subject, m.posted_at, 0, m.pinned, m.body FROM messages m JOIN players p ON p.id = m.author_id WHERE m.id = ?"),
		  [&Out](const FSQLitePreparedStatement& Row) {
			  Out = GetMessageRow(Row);
			  Out->Body = GetText(Row, 7);
		  },
		  int64(MessageId));
	if (Out)
	{
		Run(TEXT("INSERT OR IGNORE INTO message_reads(player_id, message_id) VALUES(?, ?)"), int64(UserId), int64(MessageId));
	}
	return Out;
}

static FString CountsFor(int64 UserId, const std::string& GroupKey)
{
	return GroupKey.empty() ? FString::Printf(TEXT("player:%lld"), UserId) : TEXT("group:") + ToFString(GroupKey);
}

int64 FBbsStore::Count(const TCHAR* Sql, int64 Id)
{
	int64 Out = 0;
	Query(Sql, [&Out](const FSQLitePreparedStatement& Row) { Out = GetInt(Row, 0); }, Id);
	return Out;
}

int FBbsStore::RecentPosts(int64_t UserId, const std::string& GroupKey)
{
	int64 Out = 0;
	Query(TEXT("SELECT COUNT(*) FROM recent_posts WHERE counts_for = ? AND posted_at > ?"), [&Out](const FSQLitePreparedStatement& Row) { Out = GetInt(Row, 0); },
		  CountsFor(UserId, GroupKey), Now() - 3600);
	return static_cast<int>(Out);
}

bool FBbsStore::DropOne(const TCHAR* Boards, int64 Id, int64 SystemId, int64 NewId, const FString& Poster, bool& bOutDropped)
{
	bOutDropped = false;
	int64 DroppedId = 0;
	const auto Dropped = [&](const FSQLitePreparedStatement& Row) {
		bOutDropped = true;
		DroppedId = GetInt(Row, 0);
	};
	// The group that hosts the boards is exempt, unless visitors have less than their share.
	FString Host;
	Query(TEXT("SELECT 'group:' || IFNULL(group_key, '') FROM systems WHERE id = ?"), [&Host](const FSQLitePreparedStatement& Row) { Row.GetColumnValueByIndex(0, Host); }, SystemId);
	int64 All = 0;
	int64 Visitors = 0;
	bool bOk = Query(*FString::Printf(TEXT("SELECT COUNT(*), IFNULL(SUM(counts_for <> ?), 0) FROM messages WHERE board_id IN (%s)"), Boards),
					 [&](const FSQLitePreparedStatement& Row) {
						 All = GetInt(Row, 0);
						 Visitors = GetInt(Row, 1);
					 },
					 Host, Id);
	if (bOk && (SystemId == bbs::kMainSystem || Visitors * 100 > All * Limits.VisitorShare))
	{
		bOk = Query(*FString::Printf(TEXT("DELETE FROM messages WHERE id = (SELECT id FROM messages WHERE board_id IN (%s) AND id <> ? AND pinned = 0 AND counts_for = ("
										  "SELECT counts_for FROM messages WHERE board_id IN (%s) AND pinned = 0 AND counts_for <> ? "
										  "GROUP BY counts_for ORDER BY COUNT(*) DESC, counts_for = ? DESC, MIN(id) LIMIT 1) ORDER BY id LIMIT 1) RETURNING id"), Boards, Boards),
					Dropped, Id, NewId, Id, Host, Poster);
	}
	if (bOk && !bOutDropped)
	{
		// Pinned ones go last.
		bOk = Query(*FString::Printf(TEXT("DELETE FROM messages WHERE id = (SELECT id FROM messages WHERE board_id IN (%s) AND id <> ? ORDER BY pinned, id LIMIT 1) RETURNING id"), Boards),
					Dropped, Id, NewId);
	}
	return bOk && (!bOutDropped || Run(TEXT("DELETE FROM message_reads WHERE message_id = ?"), DroppedId));
}

bool FBbsStore::DropOldMessages(int64 InBoardId, int64 NewId, const FString& Poster)
{
	static const TCHAR* OneBoard = TEXT("SELECT ?");
	static const TCHAR* OneSystem = TEXT("SELECT id FROM boards WHERE system_id = ?");
	const int64 SystemId = Count(TEXT("SELECT system_id FROM boards WHERE id = ?"), InBoardId);
	// Each loop stops when there is nothing left to drop.
	bool bDropped = true;
	while (bDropped && Count(TEXT("SELECT COUNT(*) FROM messages WHERE board_id = ?"), InBoardId) > Limits.PerBoard)
	{
		if (!DropOne(OneBoard, InBoardId, SystemId, NewId, Poster, bDropped))
		{
			return false;
		}
	}
	bDropped = true;
	while (bDropped && Limits.PerGroup > 0 && SystemId != bbs::kMainSystem &&
		   Count(TEXT("SELECT COUNT(*) FROM messages WHERE board_id IN (SELECT id FROM boards WHERE system_id = ?)"), SystemId) > Limits.PerGroup)
	{
		if (!DropOne(OneSystem, SystemId, SystemId, NewId, Poster, bDropped))
		{
			return false;
		}
	}
	bDropped = true;
	while (bDropped && Limits.OnServer > 0 && Count(TEXT("SELECT COUNT(*) FROM messages WHERE id > ?"), 0) > Limits.OnServer)
	{
		// From the group whose boards hold the most. The server's own boards are the last to lose any.
		const int64 Biggest = Count(TEXT("SELECT b.system_id FROM messages m JOIN boards b ON b.id = m.board_id WHERE m.id <> ? GROUP BY b.system_id "
										 "ORDER BY b.system_id = 1, COUNT(*) DESC LIMIT 1"), NewId);
		if (!DropOne(OneSystem, Biggest, Biggest, NewId, Poster, bDropped))
		{
			return false;
		}
	}
	return true;
}

bool FBbsStore::Post(int64_t UserId, int64_t InBoardId, const std::string& Subject, const std::string& Body, const std::string& GroupKey, const std::vector<std::string>& Choices, int64_t ReplyTo)
{
	const FString Payer = CountsFor(UserId, GroupKey);
	int64 NewId = 0;
	bool bOk = Db.Execute(TEXT("BEGIN IMMEDIATE"));
	bOk = bOk && Query(TEXT("INSERT INTO messages(board_id, author_id, subject, body, posted_at, counts_for, thread) VALUES(?1, ?2, IFNULL(?3, ''), IFNULL(?4, ''), ?5, ?6, "
								"IFNULL((SELECT IIF(thread = 0, id, thread) FROM messages WHERE id = ?7 AND board_id = ?1), 0)) RETURNING id"),
					   [&NewId](const FSQLitePreparedStatement& Row) { NewId = GetInt(Row, 0); }, int64(InBoardId), int64(UserId), ToFString(Subject), ToFString(Body), Now(), Payer, int64(ReplyTo));
	bOk = bOk && NewId != 0;
	// Your own post isn't new to you.
	bOk = bOk && Run(TEXT("INSERT INTO message_reads(player_id, message_id) VALUES(?, ?)"), int64(UserId), NewId);
	bOk = bOk && Run(TEXT("DELETE FROM recent_posts WHERE posted_at <= ?"), Now() - 3600);
	bOk = bOk && Run(TEXT("INSERT INTO recent_posts(counts_for, posted_at) SELECT ?, ? FROM boards b JOIN systems s ON s.id = b.system_id "
						  "WHERE b.id = ? AND 'group:' || IFNULL(s.group_key, '') <> ?"),
					 Payer, Now(), int64(InBoardId), Payer);
	if (!Choices.empty())
	{
		bOk = bOk && Run(TEXT("INSERT INTO polls(message_id, ends_at) VALUES(?, ?)"), NewId, Now() + int64(Limits.PollDays) * 86400);
		for (size_t i = 0; i < Choices.size(); ++i)
		{
			bOk = bOk && Run(TEXT("INSERT INTO poll_choices(message_id, choice, text) VALUES(?, ?, IFNULL(?, ''))"), NewId, static_cast<int32>(i), ToFString(Choices[i]));
		}
	}
	bOk = bOk && DropOldMessages(InBoardId, NewId, Payer);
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
	Query(TEXT("SELECT m.id, m.from_id, p.name, m.subject, m.sent_at, m.is_read = 0, m.saved FROM mail m JOIN players p ON p.id = m.from_id WHERE m.to_id = ? ORDER BY m.id DESC"),
		  [&Out](const FSQLitePreparedStatement& Row) { Out.push_back(GetMessageRow(Row)); }, int64(UserId));
	return Out;
}

std::optional<bbs::Message> FBbsStore::ReadMail(int64_t UserId, int64_t MailId)
{
	std::optional<bbs::Message> Out;
	Query(TEXT("SELECT m.id, m.from_id, p.name, m.subject, m.sent_at, 0, m.saved, m.body FROM mail m JOIN players p ON p.id = m.from_id WHERE m.id = ? AND m.to_id = ?"),
		  [&Out](const FSQLitePreparedStatement& Row) {
			  Out = GetMessageRow(Row);
			  Out->Body = GetText(Row, 7);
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
	// Past the limit, whoever sent the most loses their oldest, so that nobody can flood out the rest. Mail that
	// the player saved goes only when there is nothing else but the new one.
	const int64 NewId = Count(TEXT("SELECT IFNULL(MAX(id), 0) FROM mail WHERE to_id = ?"), ToId);
	bool bDropped = true;
	while (bOk && bDropped && Count(TEXT("SELECT COUNT(*) FROM mail WHERE to_id = ?"), ToId) > Limits.MailPerPlayer)
	{
		bDropped = false;
		const auto Dropped = [&bDropped](const FSQLitePreparedStatement&) { bDropped = true; };
		bOk = Query(TEXT("DELETE FROM mail WHERE id = (SELECT id FROM mail WHERE to_id = ? AND id <> ? AND saved = 0 AND from_id = ("
						 "SELECT from_id FROM mail WHERE to_id = ? AND saved = 0 GROUP BY from_id ORDER BY COUNT(*) DESC, from_id = ? DESC, MIN(id) LIMIT 1) "
						 "ORDER BY id LIMIT 1) RETURNING id"),
					Dropped, int64(ToId), NewId, int64(ToId), int64(FromId));
		if (bOk && !bDropped)
		{
			bOk = Query(TEXT("DELETE FROM mail WHERE id = (SELECT id FROM mail WHERE to_id = ? AND id <> ? ORDER BY saved, id LIMIT 1) RETURNING id"), Dropped, int64(ToId), NewId);
		}
	}
	return Db.Execute(bOk ? TEXT("COMMIT") : TEXT("ROLLBACK")) && bOk;
}

bool FBbsStore::DeleteMail(int64_t UserId, int64_t MailId)
{
	return Run(TEXT("DELETE FROM mail WHERE id = ? AND to_id = ?"), int64(MailId), int64(UserId));
}

bool FBbsStore::SetPinned(int64_t MessageId, bool bPinned)
{
	return Run(TEXT("UPDATE messages SET pinned = ? WHERE id = ?"), int32(bPinned), int64(MessageId));
}

bool FBbsStore::SetSaved(int64_t UserId, int64_t MailId, bool bSaved)
{
	return Run(TEXT("UPDATE mail SET saved = ? WHERE id = ? AND to_id = ?"), int32(bSaved), int64(MailId), int64(UserId));
}

std::vector<bbs::User> FBbsStore::FindUsers(const std::string& NameOrNumber)
{
	std::vector<bbs::User> Out;
	const auto Add = [&Out](const FSQLitePreparedStatement& Row) { Out.push_back(bbs::User{GetInt(Row, 0), GetText(Row, 1)}); };
	const FString Text = ToFString(NameOrNumber);
	if (Text.StartsWith(TEXT("#")))
	{
		Query(TEXT("SELECT id, name FROM players WHERE id = ? AND identity <> 'heyotebbs:log'"), Add, FCString::Atoi64(*Text.Mid(1)));
	}
	else
	{
		Query(TEXT("SELECT id, name FROM players WHERE name = ? COLLATE NOCASE AND identity <> 'heyotebbs:log' ORDER BY last_seen DESC LIMIT 10"), Add, Text);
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

// ------------------------------------------------------------------------------------- The server's staff

bbs::Standing FBbsStore::GetStanding(int64_t UserId)
{
	bbs::Standing Out;
	Query(TEXT("SELECT MAX(p.level, p.fixed_level), p.fixed_level, (SELECT MAX(MAX(q.level, q.fixed_level)) FROM players q WHERE q.account = p.account), "
			   "IFNULL(s.muted_until, 0), IFNULL(s.banned_until, 0) FROM players p LEFT JOIN sanctions s ON s.account = p.account WHERE p.id = ?"),
		  [&Out](const FSQLitePreparedStatement& Row) {
			  const auto Active = [&Row](int32 Column) { return GetInt(Row, Column) > Now() ? GetInt(Row, Column) : 0; };
			  Out.Level = static_cast<int>(GetInt(Row, 0));
			  Out.FixedLevel = static_cast<int>(GetInt(Row, 1));
			  Out.AccountLevel = static_cast<int>(GetInt(Row, 2));
			  Out.MutedUntil = Active(3);
			  Out.BannedUntil = Active(4);
		  },
		  int64(UserId));
	return Out;
}

bool FBbsStore::SetLevel(int64_t UserId, int Level)
{
	int64 Id = 0;
	Query(TEXT("UPDATE players SET level = ? WHERE id = ? RETURNING id"), [&Id](const FSQLitePreparedStatement& Row) { Id = GetInt(Row, 0); },
		  int32(FMath::Clamp(Level, bbs::level::Player, bbs::level::Sysop)), int64(UserId));
	return Id != 0;
}

bool FBbsStore::SetSanction(const TCHAR* Column, int64 UserId, int64 Seconds)
{
	const int64 Until = Seconds < 0 ? int64(bbs::kForever) : Seconds == 0 ? 0 : Now() + Seconds;
	return Run(*FString::Printf(TEXT("INSERT INTO sanctions(account, %s) SELECT account, ? FROM players WHERE id = ? ON CONFLICT(account) DO UPDATE SET %s = excluded.%s"), Column, Column, Column),
			   Until, UserId);
}

std::vector<bbs::PlayerInfo> FBbsStore::Players(const std::string& Filter)
{
	std::vector<bbs::PlayerInfo> Out;
	const auto Add = [&Out](const FSQLitePreparedStatement& Row) {
		Out.push_back(bbs::PlayerInfo{bbs::User{GetInt(Row, 0), GetText(Row, 1)}, GetInt(Row, 2), bbs::Standing{}});
	};
	const FString Text = ToFString(Filter);
	if (Text.StartsWith(TEXT("#")))
	{
		Query(TEXT("SELECT id, name, last_seen FROM players WHERE id = ? AND identity <> 'heyotebbs:log'"), Add, FCString::Atoi64(*Text.Mid(1)));
	}
	else
	{
		Query(TEXT("SELECT id, name, last_seen FROM players WHERE instr(lower(name), lower(IFNULL(?, ''))) > 0 AND identity <> 'heyotebbs:log' ORDER BY last_seen DESC, id DESC LIMIT 200"), Add, Text);
	}
	for (bbs::PlayerInfo& Player : Out)
	{
		Player.State = GetStanding(Player.Who.Id);
	}
	return Out;
}

int FBbsStore::DeletePostsOf(int64_t UserId)
{
	const int64 Posts = Count(TEXT("SELECT COUNT(*) FROM messages WHERE author_id = ?"), UserId);
	bool bOk = Db.Execute(TEXT("BEGIN IMMEDIATE"));
	bOk = bOk && Run(TEXT("DELETE FROM message_reads WHERE message_id IN (SELECT id FROM messages WHERE author_id = ?)"), int64(UserId));
	bOk = bOk && Run(TEXT("DELETE FROM messages WHERE author_id = ?"), int64(UserId));
	bOk = bOk && Run(TEXT("DELETE FROM offers WHERE player_id = ?"), int64(UserId));
	bOk = bOk && Run(TEXT("DELETE FROM events WHERE player_id = ?"), int64(UserId));
	return Db.Execute(bOk ? TEXT("COMMIT") : TEXT("ROLLBACK")) && bOk ? static_cast<int>(Posts) : 0;
}

bbs::ReportResult FBbsStore::AddReport(int64_t UserId, const bbs::Report& Item)
{
	using bbs::ReportResult;
	// So that nobody can bury the real ones. All characters of an account count together.
	if (Limits.ReportsPerHour > 0 && Count(TEXT("SELECT COUNT(*) FROM reported_by WHERE reported_at > strftime('%s', 'now') - 3600 AND player_id IN "
				   "(SELECT id FROM players WHERE account = (SELECT account FROM players WHERE id = ?))"), UserId) >= Limits.ReportsPerHour)
	{
		return ReportResult::TooMany;
	}
	// The same thing again is the same report. An idle screen that has changed since is another.
	int64 Id = 0;
	int64 Closed = 0;
	Query(TEXT("SELECT id, closed_at FROM reports WHERE kind = ? AND target_id = ? AND subject = IFNULL(?, '') AND body = IFNULL(?, '') ORDER BY id DESC LIMIT 1"),
		  [&](const FSQLitePreparedStatement& Row) {
			  Id = GetInt(Row, 0);
			  Closed = GetInt(Row, 1);
		  },
		  static_cast<int32>(Item.Kind), int64(Item.TargetId), ToFString(Item.Subject), ToFString(Item.Body));
	if (Closed != 0)
	{
		return ReportResult::Settled;
	}
	bool bOk = Db.Execute(TEXT("BEGIN IMMEDIATE"));
	if (Id == 0)
	{
		bOk = bOk && Query(TEXT("INSERT INTO reports(kind, target_id, author_id, author, place, subject, body, reported_at) "
								"VALUES(?, ?, ?, IFNULL(?, ''), IFNULL(?, ''), IFNULL(?, ''), IFNULL(?, ''), ?) RETURNING id"),
						   [&Id](const FSQLitePreparedStatement& Row) { Id = GetInt(Row, 0); }, static_cast<int32>(Item.Kind), int64(Item.TargetId), int64(Item.AuthorId),
						   ToFString(Item.Author), ToFString(Item.Place), ToFString(Item.Subject), ToFString(Item.Body), Now());
	}
	bool bNew = false;
	bOk = bOk && Id != 0 && Query(TEXT("INSERT OR IGNORE INTO reported_by(report_id, player_id, reported_at) VALUES(?, ?, ?) RETURNING report_id"),
								  [&bNew](const FSQLitePreparedStatement&) { bNew = true; }, Id, int64(UserId), Now());
	if (!Db.Execute(bOk ? TEXT("COMMIT") : TEXT("ROLLBACK")) || !bOk)
	{
		return ReportResult::Failed;
	}
	return bNew ? ReportResult::Sent : ReportResult::Already;
}

std::vector<bbs::Report> FBbsStore::Reports()
{
	std::vector<bbs::Report> Out;
	// SQLite takes the other columns from the row that has the MIN, which is the first player's.
	Query(TEXT("SELECT r.id, r.kind, r.target_id, r.author_id, r.author, r.place, r.subject, r.body, r.reported_at, COUNT(b.player_id), IFNULL(b.player_id, 0), IFNULL(p.name, ''), "
			   "MIN(b.reported_at * 1000000 + b.player_id) FROM reports r LEFT JOIN reported_by b ON b.report_id = r.id LEFT JOIN players p ON p.id = b.player_id "
			   "WHERE r.closed_at = 0 GROUP BY r.id ORDER BY r.id LIMIT 200"),
		  [&Out](const FSQLitePreparedStatement& Row) {
			  bbs::Report Item;
			  Item.Id = GetInt(Row, 0);
			  Item.Kind = static_cast<bbs::Report::What>(FMath::Clamp<int64>(GetInt(Row, 1), 0, 4));
			  Item.TargetId = GetInt(Row, 2);
			  Item.AuthorId = GetInt(Row, 3);
			  Item.Author = GetText(Row, 4);
			  Item.Place = GetText(Row, 5);
			  Item.Subject = GetText(Row, 6);
			  Item.Body = GetText(Row, 7);
			  Item.At = GetInt(Row, 8);
			  Item.Reporters = static_cast<int>(GetInt(Row, 9));
			  Item.Reporter = bbs::User{GetInt(Row, 10), GetText(Row, 11)};
			  Out.push_back(std::move(Item));
		  });
	return Out;
}

int FBbsStore::ReportCount()
{
	return static_cast<int>(Count(TEXT("SELECT COUNT(*) FROM reports WHERE closed_at = ?"), 0));
}

bool FBbsStore::CloseReport(int64_t ReportId)
{
	bool bClosed = false;
	Query(TEXT("UPDATE reports SET closed_at = ? WHERE id = ? AND closed_at = 0 RETURNING id"), [&bClosed](const FSQLitePreparedStatement&) { bClosed = true; }, Now(), int64(ReportId));
	return bClosed;
}

void FBbsStore::AddLog(const std::string& Who, const std::string& What)
{
	Run(TEXT("INSERT INTO staff_log(at, who, what) VALUES(?, IFNULL(?, ''), IFNULL(?, ''))"), Now(), ToFString(Who), ToFString(What));
	Run(TEXT("DELETE FROM staff_log WHERE id <= (SELECT MAX(id) FROM staff_log) - 5000"));
	UE_LOG(LogHeyoteBBS, Log, TEXT("%s %s"), *ToFString(Who), *ToFString(What));
}

std::vector<bbs::LogLine> FBbsStore::StaffLog()
{
	std::vector<bbs::LogLine> Out;
	Query(TEXT("SELECT at, who, what FROM staff_log ORDER BY id DESC LIMIT 500"),
		  [&Out](const FSQLitePreparedStatement& Row) { Out.push_back(bbs::LogLine{GetInt(Row, 0), GetText(Row, 1), GetText(Row, 2)}); });
	return Out;
}

// ------------------------------------------------------------------------- Moving and closing a group's system

void FBbsStore::NoteLeader(int64 SystemId)
{
	Run(TEXT("UPDATE systems SET leader_id = IFNULL((SELECT id FROM players p WHERE p.group_key = systems.group_key AND p.leads = 1 ORDER BY p.last_seen DESC, p.id DESC LIMIT 1), 0) WHERE id = ?"), SystemId);
}

std::vector<bbs::GroupBoard> FBbsStore::GroupBoards(bool bCounts)
{
	const TCHAR* Counts = bCounts ? TEXT("(SELECT COUNT(*) FROM boards b WHERE b.system_id = s.id AND b.position >= 0), "
										 "(SELECT COUNT(*) FROM messages m JOIN boards b ON b.id = m.board_id WHERE b.system_id = s.id) ")
								  : TEXT("0, 0 ");
	std::vector<bbs::GroupBoard> Out;
	Query(*(FString(TEXT("SELECT s.id, s.name, IFNULL(s.group_key, s.closed_key), s.visitors, s.color, s.color2, s.idle, s.idle_by, s.closed_at, s.offered_to, s.offered_player, IFNULL(o.name, ''), "
			   "IFNULL(l.id, 0), IFNULL(l.name, ''), IFNULL(l.last_seen, 0), ")) + Counts +
			TEXT("FROM systems s LEFT JOIN players l ON l.id = s.leader_id LEFT JOIN players o ON o.id = s.offered_player WHERE s.id <> 1 ORDER BY s.id")),
		  [&Out](const FSQLitePreparedStatement& Row) {
			  bbs::GroupBoard B;
			  B.Info = GetSystemRow(Row);
			  B.ClosedAt = GetInt(Row, 8);
			  B.OfferedTo = GetText(Row, 9);
			  B.OfferedPlayer = bbs::User{GetInt(Row, 10), GetText(Row, 11)};
			  B.Leader = bbs::User{GetInt(Row, 12), GetText(Row, 13)};
			  B.LeaderSeen = GetInt(Row, 14);
			  B.Boards = static_cast<int>(GetInt(Row, 15));
			  B.Messages = static_cast<int>(GetInt(Row, 16));
			  Out.push_back(std::move(B));
		  });
	return Out;
}

bbs::Group FBbsStore::GroupOf(int64_t UserId)
{
	bbs::Group Out;
	Query(TEXT("SELECT group_key, leads FROM players WHERE id = ?"),
		  [&Out](const FSQLitePreparedStatement& Row) {
			  Out.Key = GetText(Row, 0);
			  Out.Leader = GetInt(Row, 1) != 0;
		  },
		  int64(UserId));
	return Out;
}

bool FBbsStore::OfferSystem(int64_t SystemId, const std::string& GroupKey, int64_t ToUser)
{
	return Run(TEXT("UPDATE systems SET offered_to = IFNULL(?, ''), offered_player = ? WHERE id = ? AND id <> 1 AND closed_at = 0"), ToFString(GroupKey), int64(ToUser), int64(SystemId));
}

bool FBbsStore::CloseSystem(int64_t SystemId)
{
	++SystemsVersion;
	bool bClosed = false;
	Query(TEXT("UPDATE systems SET closed_at = ?, closed_key = IFNULL(group_key, ''), group_key = NULL, offered_to = '', offered_player = 0 WHERE id = ? AND id <> 1 AND closed_at = 0 RETURNING id"),
		  [&bClosed](const FSQLitePreparedStatement&) { bClosed = true; }, Now(), int64(SystemId));
	return bClosed;
}

bool FBbsStore::MoveSystem(int64_t SystemId, const std::string& GroupKey)
{
	const FString Key = ToFString(GroupKey);
	const auto Target = SystemOfGroup(GroupKey);
	FString OldKey;
	Query(TEXT("SELECT IFNULL(group_key, closed_key) FROM systems WHERE id = ? AND id <> 1"), [&OldKey](const FSQLitePreparedStatement& Row) { Row.GetColumnValueByIndex(0, OldKey); }, int64(SystemId));
	if (Key.IsEmpty() || OldKey.IsEmpty() || (Target && Target->Id == SystemId))
	{
		return false;
	}
	++SystemsVersion;
	bool bOk = Db.Execute(TEXT("BEGIN IMMEDIATE"));
	// What the old group wrote is the host's still, not a visitor's, or it would be the first to be dropped.
	bOk = bOk && Run(TEXT("UPDATE messages SET counts_for = 'group:' || ? WHERE counts_for = 'group:' || ? AND board_id IN (SELECT id FROM boards WHERE system_id = ?)"), Key, OldKey, int64(SystemId));
	// The rights were for the old group's members, and the offer has been taken.
	bOk = bOk && (OldKey == Key || Run(TEXT("DELETE FROM rights WHERE system_id = ?"), int64(SystemId)));
	if (!Target)
	{
		// Another may have taken the name while it was closed.
		bOk = bOk && Run(TEXT("UPDATE systems SET name = 'Board ' || id WHERE id = ? AND EXISTS(SELECT 1 FROM systems o WHERE o.id <> systems.id AND o.closed_at = 0 AND o.name = systems.name COLLATE NOCASE)"), int64(SystemId));
		bOk = bOk && Run(TEXT("UPDATE systems SET group_key = ?, closed_at = 0, closed_key = '', offered_to = '', offered_player = 0 WHERE id = ?"), Key, int64(SystemId));
		NoteLeader(SystemId);
	}
	else
	{
		// Both probably have a General. Say whose the new one was.
		bOk = bOk && Run(TEXT("UPDATE boards SET name = substr(name, 1, 13) || ' (' || substr((SELECT name FROM systems WHERE id = ?1), 1, 10) || ')' WHERE system_id = ?1 AND position >= 0 "
							  "AND EXISTS(SELECT 1 FROM boards o WHERE o.system_id = ?2 AND o.position >= 0 AND o.name = boards.name COLLATE NOCASE)"), int64(SystemId), int64(Target->Id));
		// After the boards that are there already.
		const int64 Last = Count(TEXT("SELECT IFNULL(MAX(position), 0) + 1 FROM boards WHERE system_id = ?"), Target->Id);
		bOk = bOk && Run(TEXT("DELETE FROM carries WHERE system_id = ? OR (system_id = ? AND board_id IN (SELECT id FROM boards WHERE system_id = ?))"), int64(SystemId), int64(Target->Id), int64(SystemId));
		bOk = bOk && Run(TEXT("UPDATE boards SET system_id = ?, position = position + ? WHERE system_id = ?"), int64(Target->Id), Last, int64(SystemId));
		bOk = bOk && Run(TEXT("DELETE FROM rights WHERE system_id = ?"), int64(SystemId));
		bOk = bOk && Run(TEXT("UPDATE events SET system_id = ? WHERE system_id = ?"), int64(Target->Id), int64(SystemId));
		bOk = bOk && Run(TEXT("DELETE FROM systems WHERE id = ?"), int64(SystemId));
	}
	return Db.Execute(bOk ? TEXT("COMMIT") : TEXT("ROLLBACK")) && bOk;
}

void FBbsStore::DeleteOldSystems()
{
	TArray<int64> Old;
	Query(TEXT("SELECT id FROM systems WHERE closed_at > 0 AND closed_at < ?"), [&Old](const FSQLitePreparedStatement& Row) { Old.Add(GetInt(Row, 0)); }, Now() - int64(bbs::kReopenDays) * 86400);
	for (const int64 Id : Old)
	{
		DeleteSystem(Id);
	}
}

bool FBbsStore::CopyTo(const FString& File)
{
	// A consistent copy without the free space, made by SQLite itself.
	return Run(TEXT("VACUUM INTO ?"), File);
}
