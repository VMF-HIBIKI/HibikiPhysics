#pragma once

#include <HibikiPhysics/IntermediateScene.h>
#include <string_view>

namespace HibikiPhysics::detail
{
struct XmlAttribute
{
	std::string_view mName;
	std::string		 mValue;
	SourceLocation	 mLocation;
};
struct XmlEvent
{
	enum class Kind
	{
		Start,
		End,
		Eof
	};
	Kind					  mKind = Kind::Eof;
	std::string_view		  mName;
	SourceLocation			  mLocation;
	std::vector<XmlAttribute> mAttributes;
};
struct XmlFailure
{
	ImportDiagnostic mDiagnostic;
};

// Views into the input live only through Decode. End events include the original byte range.
class XmlSubsetReader
{
  public:
	explicit XmlSubsetReader(std::string_view inText);
	XmlEvent Next(bool inAppearance);

  private:
	struct Frame
	{
		std::string_view		   mName;
		SourceLocation			   mLocation;
		std::array<std::size_t, 4> mCounts{};
	};
	std::string_view   mText;
	std::size_t		   mOffset = 0, mLine = 1, mColumn = 1, mElements = 0;
	bool			   mRootSeen = false, mEmptyEnd = false, mDeclarationAllowed = true;
	std::vector<Frame> mStack;
	std::string_view   mCurrentAttribute;

	[[nodiscard]] char			 Peek() const;
	[[nodiscard]] bool			 At(std::string_view token) const;
	void						 Advance();
	void						 Consume(std::size_t count);
	void						 Space();
	[[nodiscard]] SourceLocation Location() const;
	[[noreturn]] void			 Fail(ImportCode code, std::string message) const;
	std::string_view			 Name();
	char						 Entity();
	std::vector<XmlAttribute>	 Attributes(bool declaration);
	void						 Comment();
	void						 Declaration();
	XmlEvent					 Start();
	XmlEvent					 End();
};
} // namespace HibikiPhysics::detail
