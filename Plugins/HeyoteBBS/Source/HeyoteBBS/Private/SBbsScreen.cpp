// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#include "SBbsScreen.h"

#include "Core/BbsCore.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"

void FBbsScreenModel::Reset(int32 InColumns, int32 InRows)
{
	Columns = InColumns;
	Rows = InRows;
	Chars.Init(TEXT(' '), Columns * Rows);
	Attrs.Init(7, Columns * Rows);
	CursorX = CursorY = -1;
}

void FBbsScreenModel::Put(int32 X, int32 Y, const FString& Text, uint8 Attr)
{
	for (int32 i = 0; i < Text.Len(); ++i, ++X)
	{
		if (X >= 0 && X < Columns && Y >= 0 && Y < Rows)
		{
			Chars[Y * Columns + X] = Text[i];
			Attrs[Y * Columns + X] = Attr;
		}
	}
}

FString FBbsScreenModel::ToString() const
{
	FString Out;
	for (int32 Y = 0; Y < Rows; ++Y)
	{
		Out += FString::ConstructFromPtrSize(&Chars[Y * Columns], Columns).TrimEnd() + TEXT("\n");
	}
	return Out;
}

static const FLinearColor& Color(int32 Index)
{
	static const FLinearColor Colors[16] = {
		FColor(0, 0, 0),	  FColor(0, 0, 170),	FColor(0, 170, 0),	  FColor(0, 170, 170),	 FColor(170, 0, 0),	   FColor(170, 0, 170),
		FColor(170, 85, 0),	  FColor(170, 170, 170), FColor(85, 85, 85),   FColor(85, 85, 255),	 FColor(85, 255, 85),  FColor(85, 255, 255),
		FColor(255, 85, 85),  FColor(255, 85, 255), FColor(255, 255, 85), FColor(255, 255, 255)};
	return Colors[Index & 15];
}

void SBbsScreen::Construct(const FArguments& InArgs)
{
	Model = InArgs._Model;
	OnKey = InArgs._OnKey;
	Font = FCoreStyle::GetDefaultFontStyle("Mono", InArgs._FontSize);
	const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	CellSize.X = static_cast<float>(Measure->Measure(FString::ChrN(100, TEXT('M')), Font).X) / 100.f;
	CellSize.Y = static_cast<float>(Measure->GetMaxCharacterHeight(Font));
	// The screen changes whenever a message arrives from the server.
	ForceVolatile(true);
}

FVector2D SBbsScreen::ComputeDesiredSize(float) const
{
	return FVector2D(CellSize.X * Model->Columns, CellSize.Y * Model->Rows);
}

int32 SBbsScreen::OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&, FSlateWindowElementList& Out, int32 LayerId, const FWidgetStyle&, bool) const
{
	const FSlateBrush* White = FCoreStyle::Get().GetBrush("GenericWhiteBox");
	const auto Box = [&](int32 X, int32 Y, int32 Width, const FLinearColor& Tint, int32 Layer, float Top = 0.f) {
		const FVector2f Size(CellSize.X * Width, CellSize.Y * (1.f - Top));
		const FVector2f At(CellSize.X * X, CellSize.Y * (Y + Top));
		FSlateDrawElement::MakeBox(Out, Layer, Geometry.ToPaintGeometry(Size, FSlateLayoutTransform(At)), White, ESlateDrawEffect::None, Tint);
	};
	FSlateDrawElement::MakeBox(Out, LayerId, Geometry.ToPaintGeometry(), White, ESlateDrawEffect::None, Color(0));
	for (int32 Y = 0; Y < Model->Rows; ++Y)
	{
		for (int32 X = 0; X < Model->Columns;)
		{
			const int32 Back = Model->Attrs[Y * Model->Columns + X] >> 4;
			int32 End = X + 1;
			while (End < Model->Columns && Model->Attrs[Y * Model->Columns + End] >> 4 == Back)
			{
				++End;
			}
			if (Back != 0)
			{
				Box(X, Y, End - X, Color(Back), LayerId + 1);
			}
			X = End;
		}
		// Each character is placed on its own, so that the columns line up whatever the font has for it.
		for (int32 X = 0; X < Model->Columns; ++X)
		{
			const TCHAR C = Model->Chars[Y * Model->Columns + X];
			if (C != TEXT(' '))
			{
				const FVector2f At(CellSize.X * X, CellSize.Y * Y);
				FSlateDrawElement::MakeText(Out, LayerId + 2, Geometry.ToPaintGeometry(CellSize, FSlateLayoutTransform(At)), FString::Chr(C), Font,
											ESlateDrawEffect::None, Color(Model->Attrs[Y * Model->Columns + X]));
			}
		}
	}
	if (Model->CursorX >= 0 && Model->CursorY >= 0 && FMath::Fmod(FPlatformTime::Seconds(), 1.0) < 0.6)
	{
		Box(Model->CursorX, Model->CursorY, 1, Color(15), LayerId + 3, 0.8f);
	}
	return LayerId + 3;
}

FReply SBbsScreen::OnKeyDown(const FGeometry&, const FKeyEvent& Event)
{
	static const TMap<FKey, char32_t> Keys = {
		{EKeys::BackSpace, bbs::key::Back},	{EKeys::Escape, bbs::key::Escape},	 {EKeys::Up, bbs::key::Up},
		{EKeys::Down, bbs::key::Down},		{EKeys::Left, bbs::key::Left},		 {EKeys::Right, bbs::key::Right},
		{EKeys::PageUp, bbs::key::PageUp},	{EKeys::PageDown, bbs::key::PageDown}, {EKeys::Home, bbs::key::Home},
		{EKeys::End, bbs::key::End},		{EKeys::Delete, bbs::key::Delete},	 {EKeys::F2, bbs::key::Send},
		// Escape also stops Play In Editor, so there is another key for it.
		{EKeys::F4, bbs::key::Escape},
	};
	if (!OnKey.IsBound())
	{
		return FReply::Unhandled();
	}
	if (Event.GetKey() == EKeys::Enter)
	{
		OnKey.Execute(static_cast<uint16>(Event.IsControlDown() ? bbs::key::Send : bbs::key::Enter));
	}
	else if (const char32_t* Found = Keys.Find(Event.GetKey()))
	{
		OnKey.Execute(static_cast<uint16>(*Found));
	}
	else if (Event.GetKey().IsModifierKey() || Event.IsAltDown())
	{
		return FReply::Unhandled();
	}
	// The rest arrive as characters. None may reach the game, or typing would move the player.
	return FReply::Handled();
}

FReply SBbsScreen::OnKeyChar(const FGeometry&, const FCharacterEvent& Event)
{
	const TCHAR C = Event.GetCharacter();
	if (!OnKey.IsBound() || Event.IsControlDown() != Event.IsAltDown())
	{
		return FReply::Unhandled();
	}
	if (C >= 32 && C != 127 && !(C >= 0xD800 && C < 0xF900))
	{
		OnKey.Execute(static_cast<uint16>(C));
	}
	return FReply::Handled();
}

FReply SBbsScreen::OnMouseButtonDown(const FGeometry&, const FPointerEvent&)
{
	return OnKey.IsBound() ? FReply::Handled().SetUserFocus(AsShared()) : FReply::Unhandled();
}
