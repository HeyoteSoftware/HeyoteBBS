// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#pragma once

#include "CoreMinimal.h"
#include "Fonts/SlateFontInfo.h"
#include "Widgets/SLeafWidget.h"

/** A copy of the terminal's screen, for drawing. */
struct FBbsScreenModel
{
	int32 Columns = 0;
	int32 Rows = 0;
	TArray<TCHAR> Chars;
	/** Foreground | Background << 4, in the 16 classic text mode colors. */
	TArray<uint8> Attrs;
	int32 CursorX = -1;
	int32 CursorY = -1;

	void Reset(int32 InColumns, int32 InRows);
	void Put(int32 X, int32 Y, const FString& Text, uint8 Attr);
	FString ToString() const;

	/**
	 * Makes this screen more like Target, as a terminal on a slow line would: old text goes at once, then the
	 * new is typed in reading order, as far as Budget characters go. Colors and spaces are free, so that moving
	 * a highlight doesn't lag. Returns whether it is done.
	 */
	bool TypeToward(const FBbsScreenModel& Target, float& Budget);

	/** The text from one place to another, in reading order, for copying. Both ends are included. */
	FString GetText(FIntPoint From, FIntPoint To) const;
};

DECLARE_DELEGATE_OneParam(FOnBbsKey, uint16);
DECLARE_DELEGATE_OneParam(FOnBbsPaste, const FString&);

/** The player's own clipboard. The tests put another in its place. */
struct FBbsClipboard
{
	static TFunction<void(const FString&)> Set;
	static TFunction<FString()> Get;
};

/** Draws the screen, and sends the keys that are typed. */
class SBbsScreen : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SBbsScreen) : _FontSize(14.f), _BaudRate(0) {}
		SLATE_ARGUMENT(TSharedPtr<FBbsScreenModel>, Model)
		SLATE_ARGUMENT(float, FontSize)
		/** How fast text appears. 0 is at once. */
		SLATE_ARGUMENT(int32, BaudRate)
		SLATE_EVENT(FOnBbsKey, OnKey)
		SLATE_EVENT(FOnBbsPaste, OnPaste)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual void Tick(const FGeometry& Geometry, const double CurrentTime, const float DeltaTime) override;
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& CullingRect, FSlateWindowElementList& Out, int32 LayerId,
						  const FWidgetStyle& Style, bool bParentEnabled) const override;
	virtual FVector2D ComputeDesiredSize(float LayoutScale) const override;
	virtual bool SupportsKeyboardFocus() const override { return OnKey.IsBound(); }
	virtual FReply OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;
	virtual FReply OnKeyChar(const FGeometry& Geometry, const FCharacterEvent& Event) override;
	virtual FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override;
	virtual FReply OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event) override;
	virtual FReply OnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event) override;
	virtual FCursorReply OnCursorQuery(const FGeometry& Geometry, const FPointerEvent& Event) const override;

	/** Ctrl+C and the like are WordStar's, and not for the clipboard. Remembered on the player's computer. */
	bool bWordStar = false;

private:
	const FBbsScreenModel& GetShown() const { return BaudRate > 0 ? Shown : *Model; }
	FIntPoint CellAt(const FGeometry& Geometry, const FPointerEvent& Event) const;
	void Send(char32_t Key) const { OnKey.Execute(static_cast<uint16>(Key)); }
	void Copy();

	/** What the mouse was dragged over. Nothing, if the start is below 0. */
	FIntPoint SelectFrom = FIntPoint(-1, -1);
	FIntPoint SelectTo = FIntPoint(-1, -1);
	/** The last key was the first of a WordStar command, so the next belongs to it. */
	bool bAfterPrefix = false;
	TSharedPtr<FBbsScreenModel> Model;
	/** As much of Model as has arrived, if there is a baud rate. */
	FBbsScreenModel Shown;
	int32 BaudRate = 0;
	float Budget = 0.f;
	FOnBbsKey OnKey;
	FOnBbsPaste OnPaste;
	FSlateFontInfo Font;
	FVector2f CellSize = FVector2f::ZeroVector;
};
