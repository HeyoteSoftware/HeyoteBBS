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
};

DECLARE_DELEGATE_OneParam(FOnBbsKey, uint16);

/** Draws the screen, and sends the keys that are typed. */
class SBbsScreen : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SBbsScreen) : _FontSize(14.f) {}
		SLATE_ARGUMENT(TSharedPtr<FBbsScreenModel>, Model)
		SLATE_ARGUMENT(float, FontSize)
		SLATE_EVENT(FOnBbsKey, OnKey)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& CullingRect, FSlateWindowElementList& Out, int32 LayerId,
						  const FWidgetStyle& Style, bool bParentEnabled) const override;
	virtual FVector2D ComputeDesiredSize(float LayoutScale) const override;
	virtual bool SupportsKeyboardFocus() const override { return OnKey.IsBound(); }
	virtual FReply OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;
	virtual FReply OnKeyChar(const FGeometry& Geometry, const FCharacterEvent& Event) override;
	virtual FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override;

private:
	TSharedPtr<FBbsScreenModel> Model;
	FOnBbsKey OnKey;
	FSlateFontInfo Font;
	FVector2f CellSize = FVector2f::ZeroVector;
};
