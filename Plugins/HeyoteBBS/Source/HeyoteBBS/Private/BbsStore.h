// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#pragma once

#include "Core/BbsCore.h"
#include "Core/BbsText.h"
#include "CoreMinimal.h"
#include "HAL/PlatformTime.h"
#include "SQLiteDatabase.h"

struct FBbsBoardSettings;

/** How much is kept. 0 is no limit, except for the first two and the share. */
struct FBbsLimits
{
	int32 PerBoard = 500;
	int32 MailPerPlayer = 200;
	int32 PerGroup = 1000;
	int32 OnServer = 20000;
	/** Of a group's boards, for all visitors together, in percent. */
	int32 VisitorShare = 25;
	/** By each account. 0 is no limit. */
	int32 ReportsPerHour = 10;
	/** On the trade board, by each account. 0 is none at all. */
	int32 OffersPerPlayer = 5;
	int32 OfferDays = 7;
	int32 PollDays = 7;
	/** On each calendar. 0 is none at all. */
	int32 EventsPerCalendar = 20;
	int32 AnnouncementDays = 7;
};

/** The board's database. Only the server has one. */
class FBbsStore final : public bbs::Store
{
public:
	virtual ~FBbsStore() override;

	bool Open(const FString& Path, const FString& SystemName, const TArray<FBbsBoardSettings>& Boards, const FBbsLimits& InLimits, FString& OutError);
	void Close();

	/** A random ID that this database keeps for good. */
	const FString& GetBoardId() const { return BoardId; }

	/**
	 * Finds the player with this account, or adds them, and updates their name. 0 if it failed.
	 * FixedLevel is what the settings make them, one of bbs::level.
	 */
	int64 Login(const FString& Identity, const FString& Name, int32 FixedLevel = 0);

	/** The player with this account, or 0. Unlike Login, it changes nothing. */
	int64 FindPlayer(const FString& Identity);

	/** What came since the player last logged off, and they haven't read: mail, and posts by others on one system. */
	int32 NewMail(int64 PlayerId);
	int32 NewPosts(int64 PlayerId, int64 SystemId);
	/** They know of everything that is there now. */
	void MarkSeen(int64 PlayerId, bool bMail, bool bPosts);

	/** Deletes a player and everything they wrote or were sent. */
	bool ForgetPlayer(int64 PlayerId);

	/** Deletes a group's system, with its boards and their messages. Not the server's own. */
	bool DeleteSystem(int64 SystemId);

	virtual std::vector<bbs::Board> Boards(int64_t UserId, int64_t SystemId = bbs::kMainSystem) override;
	virtual std::vector<bbs::System> Systems() override;
	virtual std::optional<bbs::System> GetSystem(int64_t SystemId) override;
	virtual std::optional<bbs::System> SystemOfGroup(const std::string& GroupKey) override;
	virtual int64_t CreateSystem(const std::string& GroupKey, const std::string& Name) override;
	virtual bool UpdateSystem(int64_t SystemId, const std::string& Name, bbs::Visitors Access) override;
	virtual int64_t AddBoard(int64_t SystemId, const std::string& Name) override;
	virtual bool UpdateBoard(int64_t InBoardId, bool bShared, bool bReadOnly) override;
	virtual bool DeleteBoard(int64_t InBoardId) override;
	virtual void SetColors(int64_t SystemId, int Color, int Color2) override;
	virtual void SetIdle(int64_t SystemId, const std::string& Text, int64_t ByUser) override;
	/** Goes up whenever a group's board is added, changed or deleted. */
	uint32 GetSystemsVersion() const { return SystemsVersion; }
	virtual std::vector<bbs::Board> NetworkBoards(int64_t SystemId) override;
	virtual void SetGroup(int64_t UserId, const bbs::Group& InGroup) override;
	virtual std::vector<bbs::Member> Members(int64_t SystemId) override;
	virtual int Rights(int64_t SystemId, int64_t UserId) override;
	virtual void SetRights(int64_t SystemId, int64_t UserId, int InRights) override;
	virtual void SetCarried(int64_t SystemId, int64_t InBoardId, bool bCarried) override;
	virtual std::vector<bbs::Message> Messages(int64_t UserId, int64_t InBoardId) override;
	virtual std::optional<bbs::Message> Read(int64_t UserId, int64_t MessageId) override;
	virtual bool Post(int64_t UserId, int64_t InBoardId, const std::string& Subject, const std::string& Body, const std::string& GroupKey = {}, const std::vector<std::string>& Choices = {}, int64_t ReplyTo = 0) override;
	virtual std::optional<bbs::Poll> GetPoll(int64_t UserId, int64_t MessageId) override;
	virtual std::vector<bbs::Message> Search(int64_t UserId, const std::vector<int64_t>& Boards, const std::string& Text) override;
	virtual std::vector<bbs::Message> OpenPolls(int64_t UserId, int64_t InBoardId) override;
	virtual bool Vote(int64_t UserId, int64_t MessageId, int Choice) override;
	virtual int RecentPosts(int64_t UserId, const std::string& GroupKey) override;
	virtual bool DeleteMessage(int64_t MessageId) override;
	virtual bool SetPinned(int64_t MessageId, bool bPinned) override;
	virtual std::vector<bbs::Announcement> Announcements() override;
	virtual bool Announce(int64_t UserId, const std::string& Text) override;
	virtual bool DeleteAnnouncement(int64_t Id) override;
	virtual int64_t SeenAnnouncement(int64_t UserId) override;
	virtual void SetSeenAnnouncement(int64_t UserId, int64_t Id) override;
	/** The newest that the player hasn't seen, or of all for 0, who never logged on. Empty if there is none. */
	FString NewAnnouncement(int64 PlayerId);
	virtual bool LogReports(int64_t SystemId) override;
	virtual void SetLogReports(int64_t SystemId, bool bOn) override;
	virtual std::vector<bbs::Event> Events(int64_t UserId, const std::vector<int64_t>& Systems) override;
	virtual bool AddEvent(int64_t UserId, int64_t SystemId, const std::string& Title, const std::string& Place, int64_t StartsAt) override;
	virtual bool DeleteEvent(int64_t EventId) override;
	virtual bool SetComing(int64_t UserId, int64_t EventId, bool bComing) override;
	virtual std::vector<bbs::User> Coming(int64_t EventId) override;
	/** The next event that the player is coming to, if it is soon. Not of a group they can no longer see. */
	FString SoonEvent(int64 PlayerId);
	virtual std::vector<bbs::Offer> Offers(int64_t UserId) override;
	virtual bool AddOffer(int64_t UserId, bool bWanted, const std::string& Item, const std::string& Price) override;
	virtual bool DeleteOffer(int64_t OfferId) override;
	virtual bool IsSilent(int64_t UserId) override;
	virtual void SetSilent(int64_t UserId, bool bSilent) override;
	virtual int TimeZone(int64_t UserId) override;
	virtual void SetTimeZone(int64_t UserId, int Minutes) override;
	virtual bool ZoneAsked(int64_t UserId) override;
	virtual void SetZoneAsked(int64_t UserId) override;
	virtual std::string Language(int64_t UserId) override;
	virtual void SetLanguage(int64_t UserId, const std::string& Code) override;
	virtual int UnreadMail(int64_t UserId) override;
	virtual std::vector<bbs::Message> Mail(int64_t UserId) override;
	virtual std::optional<bbs::Message> ReadMail(int64_t UserId, int64_t MailId) override;
	virtual bool SendMail(int64_t FromId, int64_t ToId, const std::string& Subject, const std::string& Body) override;
	virtual bool DeleteMail(int64_t UserId, int64_t MailId) override;
	virtual bool SetSaved(int64_t UserId, int64_t MailId, bool bSaved) override;
	virtual std::vector<bbs::User> FindUsers(const std::string& NameOrNumber) override;
	virtual void SetBlocked(int64_t UserId, int64_t OtherId, bool bBlocked) override;
	virtual bool IsBlocked(int64_t UserId, int64_t OtherId) override;
	virtual bbs::Standing GetStanding(int64_t UserId) override;
	virtual bool SetLevel(int64_t UserId, int Level) override;
	virtual bool SetMuted(int64_t UserId, int64_t Seconds) override { return SetSanction(TEXT("muted_until"), UserId, Seconds); }
	virtual bool SetBanned(int64_t UserId, int64_t Seconds) override { return SetSanction(TEXT("banned_until"), UserId, Seconds); }
	virtual std::vector<bbs::PlayerInfo> Players(const std::string& Filter) override;
	virtual int DeletePostsOf(int64_t UserId) override;
	virtual bbs::ReportResult AddReport(int64_t UserId, const bbs::Report& Item) override;
	virtual std::vector<bbs::Report> Reports() override;
	virtual int ReportCount() override;
	virtual bool CloseReport(int64_t ReportId) override;
	virtual void AddLog(const std::string& Who, const std::string& What) override;
	virtual std::vector<bbs::LogLine> StaffLog() override;
	virtual bool RenameBoard(int64_t InBoardId, const std::string& Name) override;
	virtual std::vector<bbs::GroupBoard> GroupBoards(bool bCounts = true) override;
	virtual bbs::Group GroupOf(int64_t UserId) override;
	virtual bool OfferSystem(int64_t SystemId, const std::string& GroupKey, int64_t ToUser) override;
	virtual bool CloseSystem(int64_t SystemId) override;
	virtual bool MoveSystem(int64_t SystemId, const std::string& GroupKey) override;

	/** Deletes the systems that were closed too long ago to be opened again. Daily, and when the board opens. */
	void DeleteOldSystems();
	/** Keeps a line for the report about that day. Only what was written before today's report is for a day before it. */
	bool AddLog(const FString& GroupKey, const bbs::GroupLine& Line, int64 When);
	/** Posts what happened on each day before this one, counted from 1970. Returns how many posts that was. */
	int32 WriteLogReports(int64 Today, int32 MaxLength);
	/** Whether the game has told anything about any group. */
	bool HasGroupLog();
	/** Copies the whole database to a new file. */
	bool CopyTo(const FString& File);

private:
	/** Not the same number in two stores, so that a device notices when a backup has been restored. */
	uint32 SystemsVersion = FPlatformTime::Cycles();
	using FRow = TFunctionRef<void(const FSQLitePreparedStatement&)>;

	/** Runs SQL with its ? parameters set, and calls Row for each result. */
	template <typename... Ts>
	bool Query(const TCHAR* Sql, FRow Row, const Ts&... Values);
	template <typename... Ts>
	bool Run(const TCHAR* Sql, const Ts&... Values);

	bool SetSanction(const TCHAR* Column, int64 UserId, int64 Seconds);
	void NoteLeader(int64 SystemId);
	bool IsNameTaken(const FString& Name, int64 ExceptSystemId);
	int64 Count(const TCHAR* Sql, int64 Id);
	/** Makes room after a post, without dropping the post itself. Call it in a transaction. */
	bool DropOldMessages(int64 InBoardId, int64 NewId, const FString& Poster);
	/**
	 * Drops one message from some of a system's boards, if there is one to drop. It comes from whoever has the
	 * most there, so that posting a lot only ever pushes out your own.
	 */
	bool DropOne(const TCHAR* Boards, int64 Id, int64 SystemId, int64 NewId, const FString& Poster, bool& bOutDropped);
	/** Deletes the boards that match a condition, and everything on them. Call it in a transaction. */
	bool DeleteBoardsWhere(const TCHAR* Condition, int64 Id);

	FSQLiteDatabase Db;
	FString BoardId;
	FBbsLimits Limits;
};
