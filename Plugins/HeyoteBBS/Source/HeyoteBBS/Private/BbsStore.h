// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#pragma once

#include "Core/BbsCore.h"
#include "CoreMinimal.h"
#include "SQLiteDatabase.h"

struct FBbsBoardSettings;

/** The board's database. Only the server has one. */
class FBbsStore final : public bbs::Store
{
public:
	virtual ~FBbsStore() override;

	bool Open(const FString& Path, const FString& SystemName, const TArray<FBbsBoardSettings>& Boards, int32 InMaxMessages, int32 InMaxMail, FString& OutError);
	void Close();

	/** A random ID that this database keeps for good. */
	const FString& GetBoardId() const { return BoardId; }

	/** Finds the player with this account, or adds them, and updates their name. 0 if it failed. */
	int64 Login(const FString& Identity, const FString& Name);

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
	virtual std::vector<bbs::Board> NetworkBoards(int64_t SystemId) override;
	virtual void SetCarried(int64_t SystemId, int64_t InBoardId, bool bCarried) override;
	virtual std::vector<bbs::Message> Messages(int64_t UserId, int64_t InBoardId) override;
	virtual std::optional<bbs::Message> Read(int64_t UserId, int64_t MessageId) override;
	virtual bool Post(int64_t UserId, int64_t InBoardId, const std::string& Subject, const std::string& Body) override;
	virtual bool DeleteMessage(int64_t MessageId) override;
	virtual int UnreadMail(int64_t UserId) override;
	virtual std::vector<bbs::Message> Mail(int64_t UserId) override;
	virtual std::optional<bbs::Message> ReadMail(int64_t UserId, int64_t MailId) override;
	virtual bool SendMail(int64_t FromId, int64_t ToId, const std::string& Subject, const std::string& Body) override;
	virtual bool DeleteMail(int64_t UserId, int64_t MailId) override;
	virtual std::vector<bbs::User> FindUsers(const std::string& NameOrNumber) override;
	virtual void SetBlocked(int64_t UserId, int64_t OtherId, bool bBlocked) override;
	virtual bool IsBlocked(int64_t UserId, int64_t OtherId) override;

private:
	using FRow = TFunctionRef<void(const FSQLitePreparedStatement&)>;

	/** Runs SQL with its ? parameters set, and calls Row for each result. */
	template <typename... Ts>
	bool Query(const TCHAR* Sql, FRow Row, const Ts&... Values);
	template <typename... Ts>
	bool Run(const TCHAR* Sql, const Ts&... Values);

	bool IsNameTaken(const FString& Name, int64 ExceptSystemId);
	/** Deletes the boards that match a condition, and everything on them. Call it in a transaction. */
	bool DeleteBoardsWhere(const TCHAR* Condition, int64 Id);

	FSQLiteDatabase Db;
	FString BoardId;
	int32 MaxMessages = 500;
	int32 MaxMail = 200;
};
