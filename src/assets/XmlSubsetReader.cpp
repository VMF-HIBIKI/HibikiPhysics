#include "XmlSubsetReader.h"
#include "ImportDiagnostics.h"

#include <algorithm>
#include <cstdint>

namespace HibikiPhysics::detail
{
namespace
{
bool Letter(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == ':';
}
std::string Display(std::string_view text)
{
	constexpr std::size_t limit = 80;
	if (text.size() <= limit)
		return std::string(text);
	// Names and decoded attribute values contain complete UTF-8 code points.
	std::size_t end = limit;
	while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xc0) == 0x80)
		--end;
	return std::string(text.substr(0, end)) + "...";
}
} // namespace
XmlSubsetReader::XmlSubsetReader(std::string_view inText) : mText(inText)
{
	if (mText.size() > 8 * 1024 * 1024)
		Fail(ImportCode::ResourceLimit, "XML input exceeds 8 MiB");
	if (At("\xEF\xBB\xBF"))
		Consume(3);
}
char XmlSubsetReader::Peek() const
{
	return mOffset < mText.size() ? mText[mOffset] : '\0';
}
bool XmlSubsetReader::At(std::string_view token) const
{
	return mText.substr(mOffset).starts_with(token);
}
SourceLocation XmlSubsetReader::Location() const
{
	SourceLocation loc;
	loc.mOffset = mOffset;
	loc.mLine = mLine;
	loc.mColumn = mColumn;
	if (!mStack.empty())
	{
		loc.mPath = mStack.back().mLocation.mPath;
		loc.mName = mStack.back().mLocation.mName;
	}
	if (!mCurrentAttribute.empty())
	{
		loc.mAttribute = Display(mCurrentAttribute);
		loc.mPath += "/@" + loc.mAttribute;
	}
	return loc;
}
[[noreturn]] void XmlSubsetReader::Fail(ImportCode code, std::string message) const
{
	throw XmlFailure{{code, ImportSeverity::Error, Location(), std::move(message), "Stopped XML parsing", {}}};
}
void XmlSubsetReader::Advance()
{
	if (mOffset == mText.size())
		Fail(ImportCode::MalformedXml, "Unexpected end of XML");
	const auto byte = static_cast<unsigned char>(Peek());
	if (byte < 0x20 && !XmlSpace(Peek()))
		Fail(ImportCode::MalformedXml, "Illegal XML character");
	if (byte >= 0x80)
	{
		const unsigned width = byte < 0xe0 ? 2 : byte < 0xf0 ? 3
															 : 4;
		if (byte < 0xc2 || byte > 0xf4 || mText.size() - mOffset < width)
			Fail(ImportCode::MalformedXml, "Invalid UTF-8 sequence");
		std::uint32_t value = byte & (0x7fU >> width);
		for (unsigned i = 1; i < width; ++i)
		{
			const auto next = static_cast<unsigned char>(mText[mOffset + i]);
			if ((next & 0xc0) != 0x80)
				Fail(ImportCode::MalformedXml, "Invalid UTF-8 continuation");
			value = (value << 6) | (next & 0x3f);
		}
		if ((width == 3 && value < 0x800) || (width == 4 && value < 0x10000) || value > 0x10ffff ||
			(value >= 0xd800 && value <= 0xdfff) || value == 0xfffe || value == 0xffff)
			Fail(ImportCode::MalformedXml, "Invalid UTF-8 or XML character");
		mOffset += width;
		mColumn += width;
		return;
	}
	const char c = mText[mOffset++];
	if (c == '\r' || c == '\n')
	{
		if (c != '\n' || mOffset == 1 || mText[mOffset - 2] != '\r')
			++mLine;
		mColumn = 1;
	}
	else
		++mColumn;
}
void XmlSubsetReader::Consume(std::size_t count)
{
	const auto end = mOffset + count;
	while (mOffset < end)
		Advance();
}
void XmlSubsetReader::Space()
{
	while (XmlSpace(Peek()))
		Advance();
}
std::string_view XmlSubsetReader::Name()
{
	const auto start = mOffset;
	if (!Letter(Peek()))
		Fail(ImportCode::MalformedXml, "Expected an ASCII XML name");
	while (Letter(Peek()) || (Peek() >= '0' && Peek() <= '9') || Peek() == '-' || Peek() == '.')
	{
		if (Peek() == ':')
			Fail(ImportCode::UnsupportedXmlFeature, "XML namespace prefixes are unsupported");
		Advance();
	}
	return mText.substr(start, mOffset - start);
}
char XmlSubsetReader::Entity()
{
	using namespace std::string_view_literals;
	static constexpr std::array entities{std::pair{"&amp;"sv, '&'}, std::pair{"&lt;"sv, '<'}, std::pair{"&gt;"sv, '>'}, std::pair{"&quot;"sv, '"'}, std::pair{"&apos;"sv, '\''}};
	for (auto [token, value] : entities)
		if (At(token))
		{
			Consume(token.size());
			return value;
		}
	Fail(ImportCode::UnsupportedXmlFeature, "Expected a predefined XML entity");
}
std::vector<XmlAttribute> XmlSubsetReader::Attributes(bool declaration)
{
	std::vector<XmlAttribute> attrs;
	while (true)
	{
		const auto beforeSpace = mOffset;
		Space();
		if (declaration ? At("?>") : (At("/>") || At(">")))
			return attrs;
		if (beforeSpace == mOffset)
			Fail(ImportCode::MalformedXml, "Expected whitespace or the end of a tag");
		if (attrs.size() == 32)
			Fail(ImportCode::ResourceLimit, "More than 32 attributes on an element");
		const auto nameOffset = mOffset;
		const auto name = Name();
		mCurrentAttribute = name;
		if (name == "xmlns")
			Fail(ImportCode::UnsupportedXmlFeature, "XML namespaces are unsupported");
		if (std::ranges::any_of(attrs, [&](const XmlAttribute &a)
								{ return a.mName == name; }))
		{
			auto loc = Location();
			loc.mOffset = nameOffset;
			loc.mColumn = mColumn - name.size();
			throw XmlFailure{{ImportCode::DuplicateField, ImportSeverity::Error, std::move(loc), "Duplicate attribute '" + Display(name) + "'", "Stopped XML parsing", {}}};
		}
		Space();
		if (Peek() != '=')
			Fail(ImportCode::MalformedXml, "Expected '=' after attribute name");
		Advance();
		Space();
		const char quote = Peek();
		if (quote != '\'' && quote != '"')
			Fail(ImportCode::MalformedXml, "Expected a quoted attribute value");
		Advance();
		auto &attr = attrs.emplace_back(XmlAttribute{name, {}, Location()});
		while (Peek() != quote)
		{
			if (Peek() == '<')
				Fail(ImportCode::MalformedXml, "Unescaped '<' in attribute");
			if (Peek() == '&')
			{
				if (declaration)
					Fail(ImportCode::MalformedXml, "Entity in XML declaration");
				attr.mValue += Entity();
			}
			else if (XmlSpace(Peek()))
			{
				// XML 1.0 attribute normalization folds CRLF before replacing whitespace.
				if (At("\r\n"))
					Advance();
				Advance();
				attr.mValue += ' ';
			}
			else
			{
				const auto start = mOffset;
				Advance();
				attr.mValue.append(mText.substr(start, mOffset - start));
			}
		}
		attr.mLocation.mEndOffset = mOffset;
		Advance();
		mCurrentAttribute = {};
	}
}
void XmlSubsetReader::Comment()
{
	Consume(4);
	while (!At("--"))
		Advance();
	if (!At("-->"))
		Fail(ImportCode::MalformedXml, "Illegal '--' in comment");
	Consume(3);
}
void XmlSubsetReader::Declaration()
{
	Consume(5);
	auto attrs = Attributes(true);
	if (attrs.empty() || attrs[0].mName != "version" || attrs[0].mValue != "1.0")
		Fail(ImportCode::UnsupportedXmlFeature, "Expected an XML 1.0 declaration");
	if (attrs.size() > 1)
	{
		auto encoding = attrs[1].mValue;
		for (auto &c : encoding)
			if (c >= 'a' && c <= 'z')
				c = static_cast<char>(c - 'a' + 'A');
		if (attrs.size() != 2 || attrs[1].mName != "encoding" || encoding != "UTF-8")
			Fail(ImportCode::UnsupportedXmlFeature, "Only the optional UTF-8 encoding declaration is supported");
	}
	Consume(2);
}
XmlEvent XmlSubsetReader::Start()
{
	if (mStack.size() == 128 || mElements == 100000)
		Fail(ImportCode::ResourceLimit, "Exceeded XML depth or element count");
	if (mStack.empty() && mRootSeen)
		Fail(ImportCode::MalformedXml, "Multiple XML roots");
	++mElements;
	auto loc = Location();
	Advance();
	const auto name = Name();
	// Only these schema elements repeat. Keep their ordinals independently of unknown names.
	static constexpr std::array<std::string_view, 4> repeated{"link", "joint", "visual", "collision"};
	auto											 path = "/" + Display(name);
	auto											 it = std::ranges::find(repeated, name);
	if (!mStack.empty() && it != repeated.end())
		path += "[" + std::to_string(++mStack.back().mCounts[static_cast<std::size_t>(it - repeated.begin())]) + "]";
	if (loc.mPath.size() < 500)
		loc.mPath += path;
	mStack.push_back({name, loc, {}});
	mRootSeen = true;
	auto attrs = Attributes(false);
	if (const auto named = std::ranges::find(attrs, "name", &XmlAttribute::mName); named != attrs.end())
	{
		loc.mName = Display(named->mValue);
		mStack.back().mLocation.mName = loc.mName;
		for (auto &attr : attrs)
			attr.mLocation.mName = loc.mName;
	}
	mEmptyEnd = At("/>");
	Consume(mEmptyEnd ? 2 : 1);
	return {XmlEvent::Kind::Start, name, std::move(loc), std::move(attrs)};
}
XmlEvent XmlSubsetReader::End()
{
	if (!mEmptyEnd)
	{
		Consume(2);
		auto	   loc = Location();
		const auto name = Name();
		if (mStack.empty() || name != mStack.back().mName)
			throw XmlFailure{{ImportCode::MalformedXml, ImportSeverity::Error, std::move(loc), "Mismatched end tag '" + Display(name) + "'", "Stopped XML parsing", {}}};
		Space();
		if (Peek() != '>')
			Fail(ImportCode::MalformedXml, "Expected '>'");
		Advance();
	}
	mEmptyEnd = false;
	auto frame = std::move(mStack.back());
	mStack.pop_back();
	frame.mLocation.mEndOffset = mOffset;
	return {XmlEvent::Kind::End, frame.mName, std::move(frame.mLocation), {}};
}
XmlEvent XmlSubsetReader::Next(bool inAppearance)
{
	if (mEmptyEnd)
		return End();
	while (mOffset < mText.size())
	{
		const bool declaration = mDeclarationAllowed && At("<?xml") && mText.size() - mOffset > 5 && XmlSpace(mText[mOffset + 5]);
		mDeclarationAllowed = false;
		if (declaration)
			Declaration();
		else if (At("<!--"))
			Comment();
		else if (At("<!") || At("<?"))
			Fail(ImportCode::UnsupportedXmlFeature, "Unsupported XML markup or processing instruction");
		else if (At("</"))
			return End();
		else if (Peek() == '<')
			return Start();
		else if (XmlSpace(Peek()))
			Space();
		else if (inAppearance && !mStack.empty())
		{
			if (At("]]>"))
				Fail(ImportCode::MalformedXml, "Illegal ']]>' in character data");
			if (Peek() == '&')
				Entity();
			else
				Advance();
		}
		else
			Fail(ImportCode::MalformedXml, "Unexpected character data");
	}
	if (!mStack.empty() || !mRootSeen)
		Fail(ImportCode::MalformedXml, "Missing root or closing tag");
	return {};
}
} // namespace HibikiPhysics::detail
