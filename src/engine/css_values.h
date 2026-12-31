#pragma once
#include "document.h"
#include "markup_text.h"
#include <optional>
#include <utility>

namespace web::markup {
int length(Name raw,int em,int fallback=0);
std::optional<BoxLength> calculatedLength(Name raw,int em);
std::optional<BoxLength> boxSizingLength(Name raw,int em);
std::optional<BoxLength> boxLength(Name raw,int em,bool negative=false);
std::optional<std::pair<BoxLength,BoxLength>> borderSpacingValue(Name raw,int em);
std::optional<float> spacingLength(Name raw,int em);
std::optional<std::pair<LineHeightKind,float>> lineHeightValue(Name raw,int em);
std::optional<int> fontSizeValue(Name raw,int parent);
bool fontSizeKeyword(Name raw);
std::optional<WhiteSpaceMode> whiteSpaceValue(Name raw);
std::optional<unsigned> fontWeightValue(Name raw);
std::optional<unsigned> fontStretchValue(Name raw);

constexpr unsigned variantCapsGroup=1u<<0,variantCommonLigaturesGroup=1u<<1,
    variantDiscretionaryLigaturesGroup=1u<<2,variantHistoricalLigaturesGroup=1u<<3,
    variantContextualGroup=1u<<4,variantFigureGroup=1u<<5,variantNumberSpacingGroup=1u<<6,
    variantFractionGroup=1u<<7,variantOrdinalGroup=1u<<8,variantSlashedZeroGroup=1u<<9,
    variantEastAsianGroup=1u<<10,variantEastAsianWidthGroup=1u<<11,variantRubyGroup=1u<<12,
    variantPositionGroup=1u<<13,variantAlternatesGroup=1u<<14;
constexpr unsigned variantLigaturesGroups=variantCommonLigaturesGroup|variantDiscretionaryLigaturesGroup|
    variantHistoricalLigaturesGroup|variantContextualGroup;
constexpr unsigned variantNumericGroups=variantFigureGroup|variantNumberSpacingGroup|variantFractionGroup|
    variantOrdinalGroup|variantSlashedZeroGroup;
constexpr unsigned variantEastAsianGroups=variantEastAsianGroup|variantEastAsianWidthGroup|variantRubyGroup;
constexpr unsigned variantAllGroups=variantCapsGroup|variantLigaturesGroups|variantNumericGroups|
    variantEastAsianGroups|variantPositionGroup|variantAlternatesGroup;
constexpr std::uint64_t variantLigatureFeatures=(std::uint64_t(1)<<5)-1;
constexpr std::uint64_t variantNumericFeatures=((std::uint64_t(1)<<13)-1)^((std::uint64_t(1)<<5)-1);
constexpr std::uint64_t variantEastAsianFeatures=((std::uint64_t(1)<<22)-1)^((std::uint64_t(1)<<13)-1);
constexpr std::uint64_t variantPositionFeatures=((std::uint64_t(1)<<24)-1)^((std::uint64_t(1)<<22)-1);
constexpr std::uint64_t variantAlternatesFeatures=std::uint64_t(1)<<unsigned(FontVariantFeature::HistoricalForms);
struct FontVariantState {
    FontVariantCaps caps=FontVariantCaps::Normal;
    std::uint64_t on=0,off=0;
    unsigned seen=0;
};
std::optional<FontVariantState> parseFontVariant(Name raw,unsigned allowed);

unsigned color(Name raw,unsigned fallback,unsigned currentColor=0xff000000);
struct BackgroundPosition {float x=.5f,y=.5f,offsetX=0.f,offsetY=0.f;bool fromRight=false,fromBottom=false;};
std::optional<Name> cssUrl(Name raw);
std::optional<BackgroundRepeat> backgroundRepeatValue(Name raw);
std::optional<BackgroundAttachment> backgroundAttachmentValue(Name raw);
std::optional<BackgroundBox> backgroundBoxValue(Name raw);
enum class BackgroundAxis {Both,X,Y};
std::optional<BackgroundPosition> backgroundPosition(Name raw,BackgroundAxis axis=BackgroundAxis::Both);
bool gradient(Name raw,Item& item,bool clearColor,unsigned currentColor);
std::optional<std::pair<BoxLength,BoxLength>> backgroundSize(Name raw);
} // namespace web::markup
