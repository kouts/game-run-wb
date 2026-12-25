/* Compact ReAction tag lists. The public macros keep each value next to
 * its tag. Callers pass only variable data on the stack. The codes form a
 * read-only byte array, shared by every invocation at a call site. */
#ifndef NATIVE_TAGS_H
#define NATIVE_TAGS_H

#define NATIVE_VARIABLE_TAGS(X) \
	X(LBCIA_Column, LBCIA_Column) \
	X(LBCIA_Title, LBCIA_Title) \
	X(LBCIA_Width, LBCIA_Width) \
	X(Child, LAYOUT_AddChild) \
	X(Label, CHILD_Label) \
	X(MinWidth, CHILD_MinWidth) \
	X(Caption, LAYOUT_Label) \
	X(GA_ID, GA_ID) \
	X(GA_Text, GA_Text) \
	X(LISTBROWSER_VerticalProp, LISTBROWSER_VerticalProp) \
	X(LISTBROWSER_Labels, LISTBROWSER_Labels) \
	X(LISTBROWSER_Selected, LISTBROWSER_Selected) \
	X(LISTBROWSER_ColumnInfo, LISTBROWSER_ColumnInfo) \
	X(CHOOSER_Labels, CHOOSER_Labels) \
	X(CHOOSER_Selected, CHOOSER_Selected) \
	X(CHOOSER_LabelArray, CHOOSER_LabelArray) \
	X(STRINGA_MaxChars, STRINGA_MaxChars) \
	X(STRINGA_TextVal, STRINGA_TextVal) \
	X(GA_Disabled, GA_Disabled) \
	X(STRINGA_Buffer, STRINGA_Buffer) \
	X(STRINGA_WorkBuffer, STRINGA_WorkBuffer) \
	X(STRINGA_UndoBuffer, STRINGA_UndoBuffer) \
	X(WA_Title, WA_Title) \
	X(WA_BusyPointer, WA_BusyPointer) \
	X(WA_PubScreen, WA_PubScreen) \
	X(WA_InnerWidth, WA_InnerWidth) \
	X(WA_InnerHeight, WA_InnerHeight) \
	X(WA_Left, WA_Left) \
	X(WA_Top, WA_Top) \
	X(WA_IDCMP, WA_IDCMP) \
	X(WINDOW_NewMenu, WINDOW_NewMenu) \
	X(WINDOW_RefWindow, WINDOW_RefWindow) \
	X(WA_DepthGadget, WA_DepthGadget) \
	X(SPACE_RenderHook, SPACE_RenderHook) \
	X(SPACE_MinHeight, SPACE_MinHeight) \
	X(CHOOSER_MaxLabels, CHOOSER_MaxLabels) \
	X(LAYOUT_ModifyChild, LAYOUT_ModifyChild) \
	X(LISTBROWSER_MakeVisible, LISTBROWSER_MakeVisible) \
	X(LISTBROWSER_SortColumn, LISTBROWSER_SortColumn) \
	X(CHILD_MinHeight, CHILD_MinHeight) \
	X(CHILD_MaxHeight, CHILD_MaxHeight) \
	X(LAYOUT_RemoveChild, LAYOUT_RemoveChild) \
	X(SPACE_AreaBox, SPACE_AreaBox) \
	X(LISTBROWSER_TotalNodes, LISTBROWSER_TotalNodes) \
	X(LISTBROWSER_RelColumn, LISTBROWSER_RelColumn) \
	X(LISTBROWSER_RelEvent, LISTBROWSER_RelEvent) \
	X(LISTBROWSER_SelectedNode, LISTBROWSER_SelectedNode) \
	X(WINDOW_SigMask, WINDOW_SigMask) \
	X(GA_TEXTEDITOR_Contents, GA_TEXTEDITOR_Contents) \
	X(GA_TEXTEDITOR_ReadOnly, GA_TEXTEDITOR_ReadOnly) \
	X(LABEL_Text, LABEL_Text) \
	X(BUTTON_DomainString, BUTTON_DomainString) \
	X(BUTTON_Justification, BUTTON_Justification) \
	X(PAGE_NoDispose, PAGE_NoDispose) \
	X(LISTBROWSER_MinVisible, LISTBROWSER_MinVisible) \
	X(WINDOW_Layout, WINDOW_Layout) \
	X(Runtime, TAG_IGNORE)

enum { NATIVE_INNER_GAP = 4, NATIVE_DETAILS_GAP = 5 };

#define NATIVE_FIXED_TAGS(X) \
	X(NoDisposeOff, CHILD_NoDispose, FALSE) \
	X(NoCache, CHILD_CacheDomain, FALSE) \
	X(Top, LISTBROWSER_Top, 0) \
	X(Inverted, LAYOUT_Inverted, TRUE) \
	X(Normal, LAYOUT_Inverted, FALSE) \
	X(GA_TEXTEDITOR_WrapBorder, GA_TEXTEDITOR_WrapBorder, 0) \
	X(GA_TEXTEDITOR_ReadOnly, GA_TEXTEDITOR_ReadOnly, TRUE) \
	X(GA_TEXTEDITOR_HasChanged, GA_TEXTEDITOR_HasChanged, FALSE) \
	X(BUTTON_BevelStyle, BUTTON_BevelStyle, BVS_NONE) \
	X(BUTTON_Transparent, BUTTON_Transparent, TRUE) \
	X(Vertical, LAYOUT_Orientation, LAYOUT_ORIENT_VERT) \
	X(LBCIA_Weight, LBCIA_Weight, 100) \
	X(LBCIA_Sortable, LBCIA_Sortable, TRUE) \
	X(LBCIA_SortArrow, LBCIA_SortArrow, TRUE) \
	X(EvenWidth, LAYOUT_EvenSize, TRUE) \
	X(NoDispose, CHILD_NoDispose, TRUE) \
	X(NaturalHeight, CHILD_WeightedHeight, 0) \
	X(ListHeightWeight, CHILD_WeightedHeight, 1) \
	X(NaturalWidth, CHILD_WeightedWidth, 0) \
	X(Wide, CHILD_WeightedWidth, 200) \
	X(Group, LAYOUT_BevelStyle, BVS_GROUP) \
	X(Recessed, LAYOUT_BevelStyle, BVS_DISPLAY) \
	X(StatusInset, LAYOUT_LeftSpacing, 2) \
	X(ToolbarGap, LAYOUT_InnerSpacing, 3) \
	X(SectionGap, LAYOUT_InnerSpacing, 5) \
	X(DetailsGap, LAYOUT_BottomSpacing, NATIVE_DETAILS_GAP) \
	X(TopMargin, LAYOUT_TopSpacing, 3) \
	X(BottomMargin, LAYOUT_BottomSpacing, 4) \
	X(NoDetailsGap, LAYOUT_BottomSpacing, 0) \
	X(OuterSpace, LAYOUT_SpaceOuter, TRUE) \
	X(InnerSpace, LAYOUT_SpaceInner, TRUE) \
	X(Tight, LAYOUT_SpaceInner, FALSE) \
	X(InnerGap, LAYOUT_InnerSpacing, NATIVE_INNER_GAP) \
	X(DetailsInset, LAYOUT_RightSpacing, 4) \
	X(GA_RelVerify, GA_RelVerify, TRUE) \
	X(GA_TabCycle, GA_TabCycle, TRUE) \
	X(GA_ReadOnly, GA_ReadOnly, TRUE) \
	X(GA_Underscore, GA_Underscore, 0) \
	X(CHOOSER_PopUp, CHOOSER_PopUp, TRUE) \
	X(CHOOSER_AutoFit, CHOOSER_AutoFit, TRUE) \
	X(LISTBROWSER_ShowSelected, LISTBROWSER_ShowSelected, TRUE) \
	X(LISTBROWSER_MinVisible, LISTBROWSER_MinVisible, 5) \
	X(LISTBROWSER_TitleClickable, LISTBROWSER_TitleClickable, TRUE) \
	X(LISTBROWSER_ColumnTitles, LISTBROWSER_ColumnTitles, TRUE) \
	X(WA_DragBar, WA_DragBar, TRUE) \
	X(WA_AutoAdjust, WA_AutoAdjust, TRUE) \
	X(WA_Activate, WA_Activate, TRUE) \
	X(WA_CloseGadget, WA_CloseGadget, TRUE) \
	X(WA_SizeBBottom, WA_SizeBBottom, TRUE) \
	X(WA_SizeGadget, WA_SizeGadget, TRUE) \
	X(WINDOW_Position, WINDOW_Position, WPOS_CENTERWINDOW) \
	X(BUTTON_AutoButton, BUTTON_AutoButton, BAG_POPUP) \
	X(BUTTON_Justification, BUTTON_Justification, BCJ_LEFT) \
	X(BUTTON_SoftStyle, BUTTON_SoftStyle, FSF_BOLD) \
	X(SPACE_BevelStyle, SPACE_BevelStyle, BVS_NONE) \
	X(SPACE_Transparent, SPACE_Transparent, FALSE)

#define NATIVE_VARIABLE_INDEX(name, tag) Value_##name,
#define NATIVE_FIXED_INDEX(name, tag, value) Fixed_##name,
enum NativeTag {
	NativeTagEnd,
	NATIVE_VARIABLE_TAGS(NATIVE_VARIABLE_INDEX)
	NATIVE_FIXED_TAGS(NATIVE_FIXED_INDEX)
	NativeTagCount
};
#undef NATIVE_VARIABLE_INDEX
#undef NATIVE_FIXED_INDEX

#define ValueTag(name, value) (Value_##name, (ULONG)(value))
#define RuntimeTag(key, value) (Value_Runtime, (ULONG)(key), (ULONG)(value))
#define FixedTag(name) (Fixed_##name)
#define LayoutChild(object) ValueTag(Child, object)
#define LayoutLabel(object) ValueTag(Label, object)
#define LayoutMinWidth(width) ValueTag(MinWidth, width)
#define LayoutCaption(text) ValueTag(Caption, text)
#define LayoutOwnedChild(object) LayoutChild(object), FixedTag(NoDispose)
#define OuterLayoutFields FixedTag(Vertical), FixedTag(OuterSpace), FixedTag(InnerSpace)

/* For example, ValueTag(GA_ID, id), FixedTag(GA_TabCycle) produces
 * { Value_GA_ID, Fixed_GA_TabCycle, NativeTagEnd } and one ULONG argument.
 * Selecting the field never evaluates its value. RuntimeTag supplies both
 * words when the tag itself is conditional (such as TAG_IGNORE). */
#define NATIVE_FIELD_CODE(code, ...) code,
#define NATIVE_FIELD_VALUE(code, ...) , ##__VA_ARGS__
#define NATIVE_EACH_1(f, a) f a
#define NATIVE_EACH_2(f, a, ...) f a NATIVE_EACH_1(f, __VA_ARGS__)
#define NATIVE_EACH_3(f, a, ...) f a NATIVE_EACH_2(f, __VA_ARGS__)
#define NATIVE_EACH_4(f, a, ...) f a NATIVE_EACH_3(f, __VA_ARGS__)
#define NATIVE_EACH_5(f, a, ...) f a NATIVE_EACH_4(f, __VA_ARGS__)
#define NATIVE_EACH_6(f, a, ...) f a NATIVE_EACH_5(f, __VA_ARGS__)
#define NATIVE_EACH_7(f, a, ...) f a NATIVE_EACH_6(f, __VA_ARGS__)
#define NATIVE_EACH_8(f, a, ...) f a NATIVE_EACH_7(f, __VA_ARGS__)
#define NATIVE_EACH_9(f, a, ...) f a NATIVE_EACH_8(f, __VA_ARGS__)
#define NATIVE_EACH_10(f, a, ...) f a NATIVE_EACH_9(f, __VA_ARGS__)
#define NATIVE_EACH_11(f, a, ...) f a NATIVE_EACH_10(f, __VA_ARGS__)
#define NATIVE_EACH_12(f, a, ...) f a NATIVE_EACH_11(f, __VA_ARGS__)
#define NATIVE_EACH_13(f, a, ...) f a NATIVE_EACH_12(f, __VA_ARGS__)
#define NATIVE_EACH_14(f, a, ...) f a NATIVE_EACH_13(f, __VA_ARGS__)
#define NATIVE_EACH_15(f, a, ...) f a NATIVE_EACH_14(f, __VA_ARGS__)
#define NATIVE_EACH_16(f, a, ...) f a NATIVE_EACH_15(f, __VA_ARGS__)
#define NATIVE_EACH_17(f, a, ...) f a NATIVE_EACH_16(f, __VA_ARGS__)
#define NATIVE_EACH_18(f, a, ...) f a NATIVE_EACH_17(f, __VA_ARGS__)
#define NATIVE_EACH_19(f, a, ...) f a NATIVE_EACH_18(f, __VA_ARGS__)
#define NATIVE_EACH_20(f, a, ...) f a NATIVE_EACH_19(f, __VA_ARGS__)
#define NATIVE_SELECT_EACH(a,b,c,d,e,f,g,h,i,j,k,l,m,n,o,p,q,r,s,t,each,...) each
#define NATIVE_FOR_EACH(f, ...) NATIVE_SELECT_EACH(__VA_ARGS__, \
	NATIVE_EACH_20, NATIVE_EACH_19, NATIVE_EACH_18, NATIVE_EACH_17, NATIVE_EACH_16, \
	NATIVE_EACH_15, NATIVE_EACH_14, NATIVE_EACH_13, NATIVE_EACH_12, NATIVE_EACH_11, \
	NATIVE_EACH_10, NATIVE_EACH_9, NATIVE_EACH_8, NATIVE_EACH_7, NATIVE_EACH_6, \
	NATIVE_EACH_5, NATIVE_EACH_4, NATIVE_EACH_3, NATIVE_EACH_2, NATIVE_EACH_1)(f, __VA_ARGS__)

enum { NativeTagCapacity = 20 };
#define NativeFields(...) ({ \
	static const UBYTE fields[] = { NATIVE_FOR_EACH(NATIVE_FIELD_CODE, __VA_ARGS__) NativeTagEnd }; \
	_Static_assert(sizeof(fields) <= NativeTagCapacity, "Too many ReAction tags"); \
	fields; \
}) NATIVE_FOR_EACH(NATIVE_FIELD_VALUE, __VA_ARGS__)
#define NativeWidget(base, ...) nativeWidget(base, NativeFields(__VA_ARGS__))
#define NativeLayout(...) nativeWidget(LayoutBase, NativeFields(__VA_ARGS__))
#define OwnedLayout(...) ownedLayout(NULL, NativeFields(__VA_ARGS__))

#define SetNativeAttrs(object, window, ...) setNativeAttrs((Object *)(object), window, NativeFields(__VA_ARGS__))

struct Library;
struct Window;
void setNativeAttrs(Object *object, struct Window *window, const UBYTE *fields, ...);
struct ColumnInfo *nativeColumns(ULONG count, const UBYTE *fields, ...);
Object *nativeWidget(struct Library *base, const UBYTE *fields, ...);
struct IClass;
struct TagItem;
/* Consumes all children. Pass CHILD_NoDispose, TRUE for each LAYOUT_AddChild. */
Object *ownedLayout(struct IClass *layoutClass, const UBYTE *fields, ...);
/* Like ownedLayout, with a flat list of tags. */
Object *ownedLayoutFromTags(struct IClass *layoutClass, struct TagItem *tags);

#endif
