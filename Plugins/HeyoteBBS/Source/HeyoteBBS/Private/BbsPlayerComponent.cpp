// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#include "BbsPlayerComponent.h"

#include "BbsDevice.h"
#include "BbsIdentity.h"
#include "BbsSettings.h"
#include "BbsLanguages.h"
#include "BbsStore.h"
#include "BbsSubsystem.h"
#include "Core/BbsCore.h"
#include "Core/BbsText.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HeyoteBBSLog.h"
#include "Kismet/GameplayStatics.h"
#include "Net/UnrealNetwork.h"
#include "SBbsScreen.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundWaveProcedural.h"
#include "Styling/CoreStyle.h"
#include "UObject/Package.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/SOverlay.h"

static constexpr float KeysPerSecond = 60.f;
static constexpr float MaxKeyAllowance = 400.f;
/** More than the longest message, with room for the escape sequences of a picture. */
static constexpr int32 MaxPaste = 24000;
static constexpr double SecondsBetweenPastes = 0.5;
static constexpr double SecondsBetweenNews = 5.0;
static constexpr double SecondsBetweenChimes = 3.0;
/** How far a terminal's sound carries, in cm. */
static constexpr float ChimeReach = 1500.f;

/** A bbs::Session, and what was last sent of its screen. */
class FBbsSession
{
public:
	FBbsSession(FBbsStore& Store, bbs::Host Host, bbs::User User, bbs::Device Device)
		: Session(Store, MoveTemp(Host), MoveTemp(User), MoveTemp(Device)), Sent(Session.GetScreen().Columns(), Session.GetScreen().Rows())
	{
	}

	bbs::Session Session;
	bbs::Screen Sent;
	bool bFirst = true;
	double RefreshedAt = 0.0;
};

static std::string ToUtf8(const FString& S)
{
	const FTCHARToUTF8 Text(*S, S.Len());
	return std::string(reinterpret_cast<const char*>(Text.Get()), static_cast<size_t>(Text.Length()));
}

static FString ToFString(const std::string& S)
{
	return FString(FUTF8ToTCHAR(S.data(), static_cast<int32>(S.size())));
}

UBbsPlayerComponent::UBbsPlayerComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	SetIsReplicatedByDefault(true);
}

APlayerController* UBbsPlayerComponent::GetPlayer() const
{
	return Cast<APlayerController>(GetOwner());
}

static UBbsSubsystem* GetBbs(const UActorComponent& Component)
{
	const UWorld* World = Component.GetWorld();
	return World && World->GetGameInstance() ? World->GetGameInstance()->GetSubsystem<UBbsSubsystem>() : nullptr;
}

void UBbsPlayerComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME_CONDITION(UBbsPlayerComponent, KeyBoardId, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(UBbsPlayerComponent, News, COND_OwnerOnly);
}

void UBbsPlayerComponent::BeginPlay()
{
	Super::BeginPlay();
	if (!GetPlayer())
	{
		UE_LOG(LogHeyoteBBS, Error, TEXT("BbsPlayerComponent must be on a player controller, not on %s"), *GetNameSafe(GetOwner()));
		return;
	}
	if (UBbsSubsystem* Bbs = GetOwner()->HasAuthority() ? GetBbs(*this) : nullptr)
	{
		Bbs->Players.Add(this);
		const UBbsSettings& Settings = *GetDefault<UBbsSettings>();
		FBbsStore* Store = Bbs->GetStore();
		if (Store && Settings.PlayerId != EBbsPlayerId::CharacterName && Settings.WithoutSteam == EBbsWithoutSteam::PlayerKey)
		{
			KeyBoardId = Store->GetBoardId();
		}
	}
}

void UBbsPlayerComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	CloseSession();
	HideScreen();
	if (UBbsSubsystem* Bbs = GetBbs(*this))
	{
		Bbs->Players.Remove(this);
	}
	Super::EndPlay(Reason);
}

// ---------------------------------------------------------------------------------- The player's game

ABbsDevice* UBbsPlayerComponent::FindDevice() const
{
	const APlayerController* Player = GetPlayer();
	if (!Player || !Player->GetPawn())
	{
		return nullptr;
	}
	FVector Eye;
	FRotator Look;
	Player->GetPlayerViewPoint(Eye, Look);
	ABbsDevice* Best = nullptr;
	// Within about 45 degrees of where the player looks.
	double BestDot = 0.7;
	for (TActorIterator<ABbsDevice> It(GetWorld()); It; ++It)
	{
		const double Dot = FVector::DotProduct((It->GetScreenLocation() - Eye).GetSafeNormal(), Look.Vector());
		if (Dot > BestDot && !It->GetPrompt(Player).IsEmpty())
		{
			Best = *It;
			BestDot = Dot;
		}
	}
	return Best;
}

void UBbsPlayerComponent::Use()
{
	Request(FindDevice());
}

void UBbsPlayerComponent::UseTablet()
{
	Request(GetPlayer() ? ABbsTablet::FindHeldBy(GetPlayer()->GetPawn()) : nullptr);
}

void UBbsPlayerComponent::DropTablet()
{
	ServerDropTablet();
}

void UBbsPlayerComponent::Request(ABbsDevice* Device)
{
	if (!Device || IsDeviceOpen())
	{
		return;
	}
	ServerUse(Device, MakeProof(KeyBoardId), GetGameLanguage());
}

FString UBbsPlayerComponent::MakeProof(const FString& BoardId) const
{
	return BoardId.IsEmpty() ? FString() : BbsIdentity::MakeProof(BoardId, FMath::Max(0, GetWorld()->GetOutermost()->GetPIEInstanceID()));
}

void UBbsPlayerComponent::ClientAskWho_Implementation(const FString& BoardId)
{
	ServerWho(MakeProof(BoardId));
}

FString UBbsPlayerComponent::GetNewsFor(const ABbsDevice* Device) const
{
	if (!Device || News.bSilent || IsDeviceOpen() || !Device->CanSignal(GetPlayer()))
	{
		return FString();
	}
	if (!News.Announcement.IsEmpty())
	{
		return InTheirLanguage(TEXT("ANNOUNCEMENT"));
	}
	if (!News.Event.IsEmpty())
	{
		return InTheirLanguage(TEXT("EVENT SOON"));
	}
	if (News.Mail > 0 && Device->bHasMail)
	{
		return InTheirLanguage(TEXT("NEW MAIL"));
	}
	return News.Posts > 0 && (Device->bHasNetwork || Device->GetSign().Name == News.Board) ? InTheirLanguage(TEXT("NEW POSTS")) : FString();
}

void UBbsPlayerComponent::OnRep_News(const FBbsNews& Old)
{
	const APlayerController* Player = GetPlayer();
	const double Now = FPlatformTime::Seconds();
	const bool bEvent = (!News.Event.IsEmpty() && News.Event != Old.Event) || (!News.Announcement.IsEmpty() && News.Announcement != Old.Announcement);
	if (News.bSilent || (News.Mail <= Old.Mail && News.Posts <= Old.Posts && !bEvent) || !Player || !Player->IsLocalController() || Now - LastChimeAt < SecondsBetweenChimes)
	{
		return;
	}
	LastChimeAt = Now;
	// The tablet they carry, or else the nearest device that would show it.
	ABbsDevice* From = ABbsTablet::FindHeldBy(Player->GetPawn());
	if (GetNewsFor(From).IsEmpty())
	{
		From = nullptr;
		double Nearest = FMath::Square(double(ChimeReach));
		for (TActorIterator<ABbsDevice> It(GetWorld()); It && Player->GetPawn(); ++It)
		{
			const double Distance = FVector::DistSquared(It->GetScreenLocation(), Player->GetPawn()->GetActorLocation());
			if (Distance < Nearest && !GetNewsFor(*It).IsEmpty())
			{
				From = *It;
				Nearest = Distance;
			}
		}
	}
	if (From)
	{
		PlayChime(From);
	}
	OnNewMessages.Broadcast(From);
}

void UBbsPlayerComponent::PlayChime(const ABbsDevice* Device)
{
	const UBbsSettings& Settings = *GetDefault<UBbsSettings>();
	if (Settings.NewMessageVolume <= 0.f)
	{
		return;
	}
	Chime = Settings.NewMessageSound.LoadSynchronous();
	if (!Chime)
	{
		const std::vector<int16_t> Samples = bbs::MakeChime();
		USoundWaveProcedural* Wave = NewObject<USoundWaveProcedural>(this);
		Wave->SetSampleRate(bbs::kChimeRate);
		Wave->NumChannels = 1;
		Wave->Duration = static_cast<float>(Samples.size()) / bbs::kChimeRate;
		Wave->bLooping = false;
		Wave->QueueAudio(reinterpret_cast<const uint8*>(Samples.data()), static_cast<int32>(Samples.size() * sizeof(int16_t)));
		Chime = Wave;
	}
	if (!ChimeAttenuation)
	{
		ChimeAttenuation = NewObject<USoundAttenuation>(this);
		ChimeAttenuation->Attenuation.AttenuationShapeExtents = FVector(200.f);
		ChimeAttenuation->Attenuation.FalloffDistance = ChimeReach;
	}
	UGameplayStatics::PlaySoundAtLocation(this, Chime, Device->GetScreenLocation(), FRotator::ZeroRotator, Settings.NewMessageVolume, 1.f, 0.f, ChimeAttenuation);
}

void UBbsPlayerComponent::CloseDevice()
{
	if (GetOwner()->HasAuthority())
	{
		CloseSession();
	}
	else if (IsDeviceOpen())
	{
		ServerClose();
	}
}

void UBbsPlayerComponent::TypeKey(uint16 Key)
{
	if (IsDeviceOpen())
	{
		PendingKeys.Add(Key);
		bCopying = bCopying || Key == bbs::key::Copy || Key == bbs::key::Cut;
	}
}

void UBbsPlayerComponent::PasteText(const FString& Text)
{
	if (!IsDeviceOpen() || Text.IsEmpty())
	{
		return;
	}
	// What was typed first has to arrive first.
	if (PendingKeys.Num() > 0)
	{
		ServerKeys(PendingKeys);
		PendingKeys.Reset();
	}
	ServerPaste(Text.Left(MaxPaste), Text.Len() > MaxPaste);
}

FString UBbsPlayerComponent::GetScreenText() const
{
	return Model ? Model->ToString() : FString();
}

void UBbsPlayerComponent::ClientOpened_Implementation(uint8 Columns, uint8 Rows, int32 InBaudRate)
{
	HideScreen();
	BaudRate = InBaudRate;
	Model = MakeShared<FBbsScreenModel>();
	Model->Reset(Columns, Rows);
	PendingKeys.Reset();
	bCopying = false;
	ShowScreen();
	OnDeviceOpen.Broadcast(true);
}

void UBbsPlayerComponent::ClientScreen_Implementation(const TArray<FBbsScreenRow>& Changed, int16 CursorX, int16 CursorY)
{
	if (!Model)
	{
		return;
	}
	for (const FBbsScreenRow& Row : Changed)
	{
		if (Row.Row >= Model->Rows)
		{
			continue;
		}
		int32 X = 0;
		for (int32 i = 0; i + 1 < Row.Colors.Num(); i += 2)
		{
			for (int32 n = 0; n < Row.Colors[i] && X < Model->Columns; ++n, ++X)
			{
				Model->Chars[Row.Row * Model->Columns + X] = X < Row.Text.Len() ? Row.Text[X] : TEXT(' ');
				Model->Attrs[Row.Row * Model->Columns + X] = Row.Colors[i + 1];
			}
		}
	}
	Model->CursorX = CursorX < Model->Columns ? CursorX : -1;
	Model->CursorY = CursorY < Model->Rows ? CursorY : -1;
}

void UBbsPlayerComponent::ClientClosed_Implementation()
{
	HideScreen();
	OnDeviceOpen.Broadcast(false);
}

FString UBbsPlayerComponent::InTheirLanguage(const FString& English) const
{
	const FString Code = News.Language.IsEmpty() ? GetGameLanguage() : News.Language;
	// What is after a colon was written by a player.
	FString Start, Rest;
	if (English.Split(TEXT(": "), &Start, &Rest))
	{
		const FString Other = TranslateBbs(Start + TEXT(": "), Code);
		return Other + Rest;
	}
	return TranslateBbs(English, Code);
}

void UBbsPlayerComponent::ClientNotice_Implementation(const FString& Text)
{
	OnNotice.Broadcast(InTheirLanguage(Text));
}

void UBbsPlayerComponent::ShowScreen()
{
	APlayerController* Player = GetPlayer();
	UGameViewportClient* Viewport = GetWorld()->GetGameViewport();
	if (!Viewport || !Player)
	{
		return;
	}
	const FSlateBrush* White = FCoreStyle::Get().GetBrush("GenericWhiteBox");
	const TSharedRef<SBbsScreen> Screen = SNew(SBbsScreen).Model(Model).FontSize(14.f).BaudRate(BaudRate)
		.OnKey(FOnBbsKey::CreateUObject(this, &UBbsPlayerComponent::TypeKey)).OnPaste(FOnBbsPaste::CreateUObject(this, &UBbsPlayerComponent::PasteText));
	Overlay = SNew(SOverlay)
		+ SOverlay::Slot()[SNew(SImage).Image(White).ColorAndOpacity(FLinearColor(0.f, 0.f, 0.f, 0.6f))]
		+ SOverlay::Slot().Padding(40.f)
		[
			SNew(SScaleBox).HAlign(HAlign_Center).VAlign(VAlign_Center).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::Both)
			[
				SNew(SBorder).BorderImage(White).BorderBackgroundColor(FLinearColor(0.02f, 0.02f, 0.025f)).Padding(14.f)
				[
					SNew(SBorder).BorderImage(White).BorderBackgroundColor(FLinearColor::Black).Padding(8.f)[Screen]
				]
			]
		];
	Viewport->AddViewportWidgetContent(Overlay.ToSharedRef(), 100);
	Player->FlushPressedKeys();
	FInputModeUIOnly Mode;
	Mode.SetWidgetToFocus(Screen);
	Player->SetInputMode(Mode);
	// To drag over text that is to be copied.
	bHadCursor = Player->bShowMouseCursor;
	Player->bShowMouseCursor = true;
}

void UBbsPlayerComponent::HideScreen()
{
	Model.Reset();
	PendingKeys.Reset();
	if (!Overlay)
	{
		return;
	}
	if (UGameViewportClient* Viewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr)
	{
		Viewport->RemoveViewportWidgetContent(Overlay.ToSharedRef());
	}
	Overlay.Reset();
	if (APlayerController* Player = GetPlayer(); Player && Player->IsLocalController())
	{
		Player->SetInputMode(FInputModeGameOnly());
		Player->bShowMouseCursor = bHadCursor;
	}
}

// --------------------------------------------------------------------------------------- The server

void UBbsPlayerComponent::ServerWho_Implementation(const FString& Proof)
{
	if (Proof.Len() <= 200)
	{
		KnownProof = Proof;
		NextNewsAt = 0.0;
	}
}

void UBbsPlayerComponent::UpdateNews()
{
	UBbsSubsystem* Bbs = GetBbs(*this);
	FBbsStore* Store = Bbs ? Bbs->GetStore() : nullptr;
	if (!Store || !GetPlayer()->PlayerState)
	{
		return;
	}
	if (!bAskedWho)
	{
		bAskedWho = true;
		if (!KeyBoardId.IsEmpty())
		{
			ClientAskWho(KeyBoardId);
		}
	}
	// Every time, as they may play another character now.
	bool bNewcomer = false;
	PlayerNumber = Bbs->FindPlayer(GetPlayer(), KnownProof, &bNewcomer);
	const bool bMember = PlayerNumber != 0 && Store->GetStanding(PlayerNumber).BannedUntil == 0;
	FBbsNews New;
	if (bMember || bNewcomer)
	{
		// Its first line, without colors. The rest is on the devices.
		New.Announcement = ToFString(bbs::Encode(bbs::ReadCodes(bbs::Decode(ToUtf8(Store->NewAnnouncement(PlayerNumber))), false).Text));
		if (int32 End = 0; New.Announcement.FindChar(TEXT('\n'), End))
		{
			New.Announcement.LeftInline(End);
		}
	}
	if (bMember)
	{
		New.bSilent = Store->IsSilent(PlayerNumber);
		New.Language = ToFString(Store->Language(PlayerNumber));
		New.Mail = Store->NewMail(PlayerNumber);
		New.Event = Store->SoonEvent(PlayerNumber);
		const FBbsGroup Group = Bbs->FindGroup(GetPlayer());
		if (const auto System = Group.Id.IsEmpty() ? std::nullopt : Store->SystemOfGroup(ToUtf8(Group.Id)))
		{
			New.Board = ToFString(System->Name);
			New.Posts = Store->NewPosts(PlayerNumber, System->Id);
		}
	}
	if (!(New == News))
	{
		if (!New.Announcement.IsEmpty() && New.Announcement != News.Announcement)
		{
			ClientNotice(TEXT("To all players: ") + New.Announcement);
		}
		if (!New.Event.IsEmpty() && New.Event != News.Event)
		{
			ClientNotice(TEXT("Starting soon: ") + New.Event);
		}
		const FBbsNews Old = News;
		News = New;
		// Whoever hosts the game is told here, and others by Unreal.
		OnRep_News(Old);
	}
}

void UBbsPlayerComponent::ServerUse_Implementation(ABbsDevice* Device, const FString& Proof, const FString& InLanguage)
{
	// It is only compared with those there are.
	GameLanguage = InLanguage.Left(8);
	APlayerController* Player = GetPlayer();
	// Never trust the player's game about what they can reach.
	if (!Device || !Player || Session)
	{
		return;
	}
	ABbsTablet* Tablet = Cast<ABbsTablet>(Device);
	if (Tablet && !Tablet->GetHolder())
	{
		if (Tablet->PickUp(Player))
		{
			ClientNotice(TEXT("You picked up a tablet."));
		}
		return;
	}
	if (!Device->CanUse(Player))
	{
		return;
	}
	if (Device->IsInUse())
	{
		ClientNotice(TEXT("Somebody is using it."));
		return;
	}
	OpenSession(Device, Proof);
}

void UBbsPlayerComponent::OpenSession(ABbsDevice* Device, const FString& Proof)
{
	UBbsSubsystem* Bbs = GetBbs(*this);
	UBbsSubsystem::FLogin Login;
	FString Error;
	if (!Bbs || !Bbs->Login(GetPlayer(), Proof, Login, Error))
	{
		ClientNotice(Error);
		return;
	}
	PlayerNumber = Login.PlayerNumber;
	KnownProof = Proof;
	PlayerName = Login.Name;
	PlayerGroup = Bbs->FindGroup(GetPlayer());

	const UBbsSettings& Settings = *GetDefault<UBbsSettings>();
	bbs::Host Host;
	Host.SystemName = ToUtf8(Settings.SystemName);
	Host.Languages = &GetBbsLanguages();
	Host.GameLanguage = ToUtf8(GameLanguage);
	Host.UserGroup = bbs::Group{ToUtf8(PlayerGroup.Id), ToUtf8(PlayerGroup.Name), PlayerGroup.bLeader};
	Host.GroupSystems = Settings.bGroupBoards && Bbs->GetGroup.IsBound();
	Host.MaxGroupBoards = Settings.MaxBoardsPerGroup;
	Host.MaxGroupMessages = Settings.MaxMessagesPerGroup;
	Host.MaxGroupPostsPerHour = Settings.MaxGroupPostsPerHour;
	Host.MaxSubject = Settings.MaxSubjectLength;
	Host.MaxBody = Settings.MaxMessageLength;
	Host.MaxIdle = Settings.MaxIdleTextLength;
	Host.MaxOffers = Settings.MaxOffersPerPlayer;
	Host.MaxEvents = Settings.MaxEventsPerCalendar;
	Host.NewsFirst = Settings.bWhatsNewFirst;
	Host.HasGroupLog = Settings.bGroupLogReports && Bbs->GetStore() && Bbs->GetStore()->HasGroupLog();
	if (Settings.PlayerId == EBbsPlayerId::CharacterName)
	{
		Host.Notice = "TEST MODE: mail is NOT private. Anyone can log on with your name.";
	}
	// The session belongs to this component, and the subsystem outlives it.
	Host.Online = [Bbs] {
		std::vector<bbs::User> Out;
		for (const TWeakObjectPtr<UBbsPlayerComponent>& Other : Bbs->Players)
		{
			if (Other.IsValid() && Other->Session)
			{
				Out.push_back(bbs::User{Other->PlayerNumber, ToUtf8(Other->PlayerName)});
			}
		}
		return Out;
	};
	Host.Filter = [Bbs](const std::string& Text) {
		return Bbs->FilterText.IsBound() ? ToUtf8(Bbs->FilterText.Execute(ToFString(Text))) : Text;
	};
	Host.FormatTime = [](int64_t Time) { return ToUtf8(FDateTime::FromUnixTimestamp(Time).ToString(TEXT("%Y-%m-%d %H:%M"))); };
	Host.ReadOnlyReason = [this, Bbs] {
		const APlayerController* Player = Cast<APlayerController>(GetOwner());
		return Player && Bbs->GetReadOnlyReason.IsBound() ? ToUtf8(Bbs->GetReadOnlyReason.Execute(Player)) : std::string();
	};
	Host.WriteRefusal = [this, Bbs] { return ToUtf8(Bbs->GetWriteRefusal(PlayerNumber)); };
	Host.Written = [this, Bbs](int64_t ToId, int64_t) {
		Bbs->OnWritten(PlayerNumber);
		if (ToId != 0)
		{
			TellOthers(ToId);
		}
	};
	Host.GroupExists = [Bbs](const std::string& Key) { return !Bbs->GroupExists.IsBound() || Bbs->GroupExists.Execute(ToFString(Key)); };
	Host.Backup = [Bbs] { return Bbs->Backup(); };
	Host.LastBackup = [Bbs] { return ToUtf8(Bbs->GetLastBackup()); };
	Host.Reported = [this, Bbs] {
		for (const TWeakObjectPtr<UBbsPlayerComponent>& Other : Bbs->Players)
		{
			if (!Other.IsValid() || Other.Get() == this || Bbs->GetStore()->GetStanding(Other->PlayerNumber).Level < bbs::level::Moderator)
			{
				continue;
			}
			if (Other->Session)
			{
				Other->Session->Session.Notify("A player has reported something.");
			}
			else
			{
				Other->ClientNotice(TEXT("A player has reported something."));
			}
		}
	};

	bbs::Device Info;
	Info.Name = ToUtf8(Device->DeviceName);
	Info.Columns = Device->Columns;
	Info.Rows = Device->Rows;
	Info.HasMail = Device->bHasMail;
	Info.HasNetwork = Device->bHasNetwork;
	Info.HasTrade = Device->bHasTrade;
	Info.HomeGroup = ToUtf8(Device->GroupId);
	Info.Baud = Device->BaudRate < 0 ? GetDefault<UBbsSettings>()->BaudRate : Device->BaudRate;
	for (const FString& Tag : Device->BoardTags)
	{
		Info.BoardTags.push_back(ToUtf8(Tag));
	}
	// Set first, so that "Who is online" counts this player too.
	Session = MakeShared<FBbsSession>(*Bbs->GetStore(), MoveTemp(Host), bbs::User{PlayerNumber, ToUtf8(PlayerName)}, MoveTemp(Info));
	UsedDevice = Device;
	Device->SetInUse(true);
	LastKeyAt = FPlatformTime::Seconds();
	KeyAllowance = MaxKeyAllowance;
	ClientOpened(static_cast<uint8>(Session->Sent.Columns()), static_cast<uint8>(Session->Sent.Rows()),
				 Device->BaudRate < 0 ? GetDefault<UBbsSettings>()->BaudRate : Device->BaudRate);
	SendScreen();
}

void UBbsPlayerComponent::CloseSession()
{
	if (!Session)
	{
		return;
	}
	if (UBbsSubsystem* Bbs = GetBbs(*this); Bbs && Bbs->GetStore())
	{
		// Whatever is new there, they have seen that it is.
		Bbs->GetStore()->MarkSeen(PlayerNumber, UsedDevice.IsValid() && UsedDevice->bHasMail, Session->Session.SawOwnSystem());
	}
	NextNewsAt = 0.0;
	Session.Reset();
	if (UsedDevice.IsValid())
	{
		UsedDevice->SetInUse(false);
	}
	UsedDevice.Reset();
	ClientClosed();
}

void UBbsPlayerComponent::ServerClose_Implementation()
{
	CloseSession();
}

void UBbsPlayerComponent::ServerDropTablet_Implementation()
{
	if (ABbsTablet* Tablet = GetPlayer() ? ABbsTablet::FindHeldBy(GetPlayer()->GetPawn()) : nullptr)
	{
		Tablet->Drop();
	}
}

void UBbsPlayerComponent::ServerKeys_Implementation(const TArray<uint16>& Keys)
{
	for (const uint16 Key : Keys)
	{
		if (!Session || KeyAllowance < 1.f)
		{
			break;
		}
		KeyAllowance -= 1.f;
		LastKeyAt = FPlatformTime::Seconds();
		Session->Session.Key(Key);
		if (const std::string Copied = Session->Session.TakeCopied(); !Copied.empty())
		{
			ClientCopied(ToFString(Copied));
		}
		if (Session->Session.Closed())
		{
			CloseSession();
			TellIfBanned();
		}
	}
}

void UBbsPlayerComponent::ServerPaste_Implementation(const FString& Text, bool bCut)
{
	if (!Session || Text.Len() > MaxPaste)
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	LastKeyAt = Now;
	if (Now - LastPasteAt < SecondsBetweenPastes)
	{
		Session->Session.Notify("Wait a moment, then paste again.");
		return;
	}
	LastPasteAt = Now;
	Session->Session.Paste(ToUtf8(Text), bCut);
}

void UBbsPlayerComponent::ClientCopied_Implementation(const FString& Text)
{
	if (bCopying)
	{
		bCopying = false;
		FBbsClipboard::Set(Text.Replace(TEXT("\n"), LINE_TERMINATOR));
	}
}

void UBbsPlayerComponent::TellIfBanned()
{
	if (const FString Notice = GetBbs(*this)->GetBanNotice(PlayerNumber); !Notice.IsEmpty())
	{
		ClientNotice(Notice);
	}
}

void UBbsPlayerComponent::TellOthers(int64 ToNumber) const
{
	const UBbsSubsystem* Bbs = GetBbs(*this);
	for (const TWeakObjectPtr<UBbsPlayerComponent>& Other : Bbs->Players)
	{
		if (Other.IsValid() && Other->PlayerNumber == ToNumber)
		{
			if (Other->Session && Other.Get() != this)
			{
				Other->Session->Session.Notify("You have new mail from " + ToUtf8(PlayerName) + ".");
			}
			else if (!Other->Session)
			{
				Other->ClientNotice(TEXT("You have new mail."));
				Other->NextNewsAt = 0.0;
			}
		}
	}
}

void UBbsPlayerComponent::SendScreen()
{
	const bbs::Screen& Now = Session->Session.GetScreen();
	TArray<FBbsScreenRow> Changed;
	for (int32 Y = 0; Y < Now.Rows(); ++Y)
	{
		bool bSame = !Session->bFirst;
		for (int32 X = 0; bSame && X < Now.Columns(); ++X)
		{
			bSame = Now.At(X, Y) == Session->Sent.At(X, Y);
		}
		if (bSame)
		{
			continue;
		}
		FBbsScreenRow& Row = Changed.AddDefaulted_GetRef();
		Row.Row = static_cast<uint8>(Y);
		for (int32 X = 0; X < Now.Columns(); ++X)
		{
			const bbs::Cell& Cell = Now.At(X, Y);
			Row.Text += static_cast<TCHAR>(Cell.Ch);
			if (X > 0 && Row.Colors.Last() == Cell.Attr)
			{
				++Row.Colors[Row.Colors.Num() - 2];
			}
			else
			{
				Row.Colors.Add(1);
				Row.Colors.Add(Cell.Attr);
			}
		}
		Row.Text.TrimEndInline();
	}
	if (Changed.Num() > 0 || Now.CursorX != Session->Sent.CursorX || Now.CursorY != Session->Sent.CursorY)
	{
		Session->Sent = Now;
		Session->bFirst = false;
		ClientScreen(Changed, static_cast<int16>(Now.CursorX), static_cast<int16>(Now.CursorY));
	}
}

void UBbsPlayerComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Function)
{
	Super::TickComponent(DeltaTime, TickType, Function);
	if (PendingKeys.Num() > 0)
	{
		ServerKeys(PendingKeys);
		PendingKeys.Reset();
	}
	if (Session)
	{
		KeyAllowance = FMath::Min(MaxKeyAllowance, KeyAllowance + KeysPerSecond * DeltaTime);
		const float IdleSeconds = GetDefault<UBbsSettings>()->IdleSeconds;
		const bool bIdle = IdleSeconds > 0.f && FPlatformTime::Seconds() - LastKeyAt > IdleSeconds;
		if (bIdle || !UsedDevice.IsValid() || !UsedDevice->CanUse(GetPlayer()))
		{
			CloseSession();
		}
		else
		{
			if (const double Now = FPlatformTime::Seconds(); Now - Session->RefreshedAt > 1.0)
			{
				Session->RefreshedAt = Now;
				const UBbsSubsystem* Bbs = GetBbs(*this);
				if (!Bbs || Bbs->FindGroup(GetPlayer()) != PlayerGroup)
				{
					// They left the group, or no longer lead it. What they could reach may have changed.
					CloseSession();
					return;
				}
				Session->Session.Refresh();
				if (Session->Session.Closed())
				{
					CloseSession();
					TellIfBanned();
					return;
				}
			}
			// At most once a frame, however many keys there were.
			SendScreen();
		}
	}
	else if (const double Now = FPlatformTime::Seconds(); Now >= NextNewsAt && GetOwner()->HasAuthority() && GetPlayer())
	{
		NextNewsAt = Now + SecondsBetweenNews;
		UpdateNews();
	}
}
