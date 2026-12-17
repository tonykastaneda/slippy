// Preflight: one read-only pass over the active document that reports what
// would go wrong at print - missing fonts, overset text, low-resolution or
// missing images, spot colors, overprint, hairline strokes, hidden art, empty
// text - each finding with a count and the ids to look at. Nothing changes.

#include "Kit.h"

#include <algorithm>
#include <map>
#include <set>

namespace slippy {

namespace {

const size_t kMaxIds = 50;   // per finding; 'count' is always the full number

std::vector<AIArtHandle> AllOfType(short type)
{
	std::vector<AIArtHandle> out;
	AIMatchingArtSpec spec(type, 0, 0);
	AIArtHandle** matches = nullptr;
	ai::int32 n = 0;
	if (!sAIMatchingArt->GetMatchingArt(&spec, 1, &matches, &n) && matches) {
		for (ai::int32 i = 0; i < n; i++) out.push_back((*matches)[i]);
		sSPBlocks->FreeBlock(matches);
	}
	return out;
}

bool IsGuide(AIArtHandle art)
{
	AIBoolean guide = false;
	return ArtType(art) == kPathArt && !sAIPath->GetPathGuide(art, &guide) && guide;
}

bool White(const AIColor& c)
{
	const double e = 0.001;
	switch (c.kind) {
	case kGrayColor: return c.c.g.gray < e;
	case kFourColor: return c.c.f.cyan < e && c.c.f.magenta < e && c.c.f.yellow < e && c.c.f.black < e;
	case kThreeColor: return c.c.rgb.red > 1 - e && c.c.rgb.green > 1 - e && c.c.rgb.blue > 1 - e;
	default: return false;
	}
}

std::string SpotName(const AIColor& c)
{
	if (c.kind != kCustomColor || !sAICustomColor || !c.c.c.color) return "";
	ai::UnicodeString n;
	return sAICustomColor->GetCustomColorName(c.c.c.color, n) ? "" : S(n);
}

// One kind of problem: how many, and the first kMaxIds of them.
struct Finding {
	std::string check, issue, says;
	json::Value items = json::Value::MakeArray();
	size_t count = 0;
	void Add(json::Value item) { if (count++ < kMaxIds) items.push(item); }
	void Add(AIArtHandle art) { json::Value v; v["id"] = ArtId(art); Add(v); }
};

json::Value Preflight(const json::Value& p)
{
	AIDocumentHandle doc = ActiveDocument();
	std::set<std::string> want;
	if (p.get("checks").isArray())
		for (const json::Value& c : p.get("checks").asArray()) want.insert(Lower(c.asString()));
	auto on = [&](const char* check) { return want.empty() || want.count(check) > 0; };
	double minPpi = p.num("minPpi", 150), hairline = p.num("hairline", 0.25);

	std::vector<Finding> findings;
	auto finding = [&](const char* check, const char* issue, const char* says) -> Finding& {
		for (Finding& f : findings) if (f.issue == issue) return f;
		findings.push_back(Finding{check, issue, says});
		return findings.back();
	};
	json::Value facts;

	if (on("document")) {
		ai::int16 model = 0;
		if (!sAIDocument->GetDocumentColorModel(&model))
			facts["colorModel"] = model == kDocRGBColor ? "rgb" : model == kDocCMYKColor ? "cmyk" : model == kDocGrayColor ? "gray" : "other";
		if (sAIArtboard) {
			ai::ArtboardList list;
			if (!sAIArtboard->GetArtboardList(list)) {
				ai::ArtboardID count = 0;
				sAIArtboard->GetCount(list, count);
				facts["artboards"] = (double) count;
				sAIArtboard->ReleaseArtboardList(list);
			}
		}
		facts["path"] = DocPath(doc);
	}

	if (on("fonts") || on("text")) {
		std::map<std::string, json::Value> missing;   // font name -> its ids
		std::vector<std::string> order;
		std::vector<AIArtHandle> frames = EveryTextFrame();
		facts["textFrames"] = (double) frames.size();
		for (AIArtHandle a : frames) {
			json::Value fonts = on("fonts") ? TextMissingFonts(a) : json::Value::MakeArray();
			if (on("fonts"))
				for (const json::Value& f : fonts.asArray()) {
					std::string name = f.str("name");
					if (!missing.count(name)) { order.push_back(name); missing[name] = f; missing[name]["ids"] = json::Value::MakeArray(); }
					missing[name]["ids"].push(ArtId(a));
				}
			if (on("text")) {
				if (IsTextOverset(a)) finding("text", "overset_text", "Text doesn't fit its frame; the rest is hidden and won't print").Add(a);
				std::string text = TextOf(a);
				if (text.find_first_not_of(" \t\r\n") == std::string::npos) finding("text", "empty_text", "Empty text frame").Add(a);
			}
		}
		for (const std::string& name : order) {
			json::Value item = missing[name];
			item["frames"] = (double) item.get("ids").size();
			finding("fonts", "missing_font", "Font isn't installed; Illustrator is showing a stand-in").Add(item);
		}
	}

	if (on("images") || on("links")) {
		std::vector<AIArtHandle> images = AllOfType(kPlacedArt), raster = AllOfType(kRasterArt);
		images.insert(images.end(), raster.begin(), raster.end());
		facts["images"] = (double) images.size();
		for (AIArtHandle a : images) {
			if (on("images") && sAIVectorize) {
				AIReal dpi = 0;
				if (!sAIVectorize->GetEffectiveResolution(a, &dpi) && dpi > 0 && dpi < minPpi) {
					json::Value v;
					v["id"] = ArtId(a);
					v["effectivePpi"] = (double) dpi;
					finding("images", "low_resolution", "Image is below minPpi at its placed size").Add(v);
				}
			}
			if (on("links") && ArtType(a) == kPlacedArt && sAIPlaced) {
				ai::FilePath file;
				if (!sAIPlaced->GetPlacedFileSpecification(a, file) && !file.Exists(true)) {
					json::Value v;
					v["id"] = ArtId(a);
					v["file"] = S(file.GetFullPath());
					finding("links", "missing_link", "Linked file isn't there").Add(v);
				}
			}
		}
	}

	if (on("colors")) {
		std::map<std::string, size_t> spots;
		std::vector<AIArtHandle> paths = AllOfType(kPathArt);
		facts["paths"] = (double) paths.size();
		for (AIArtHandle a : paths) {
			if (IsGuide(a)) continue;
			AIPathStyle style;
			if (!sAIPathStyle || sAIPathStyle->GetPathStyle(a, &style, nullptr)) continue;
			if (style.strokePaint && style.stroke.width < hairline) {
				json::Value v;
				v["id"] = ArtId(a);
				v["strokeWidth"] = (double) style.stroke.width;
				finding("colors", "hairline_stroke", "Stroke is thinner than 'hairline' and may not print").Add(v);
			}
			bool fillOver = style.fillPaint && style.fill.overprint, strokeOver = style.strokePaint && style.stroke.overprint;
			if ((fillOver && White(style.fill.color)) || (strokeOver && White(style.stroke.color)))
				finding("colors", "white_overprint", "White set to overprint - it disappears when printed").Add(a);
			else if (fillOver || strokeOver)
				finding("colors", "overprint", "Set to overprint").Add(a);
			for (const std::string& s : {style.fillPaint ? SpotName(style.fill.color) : std::string(), style.strokePaint ? SpotName(style.stroke.color) : std::string()})
				if (!s.empty()) spots[s]++;
		}
		for (auto& [name, uses] : spots) {
			json::Value v;
			v["spot"] = name;
			v["paths"] = (double) uses;
			finding("colors", "spot_color", "Spot color in use - prints as its own plate unless converted").Add(v);
		}
	}

	if (on("objects")) {
		for (AIArtHandle a : AllOfType(kAnyArt)) {
			AIBoolean layerGroup = false;
			if (!sAIArt->IsArtLayerGroup(a, &layerGroup) && layerGroup) continue;
			ai::int32 attr = 0;
			if (!sAIArt->GetArtUserAttr(a, kArtHidden, &attr) && attr && !IsGuide(a))
				finding("objects", "hidden_art", "Hidden art (it won't print, and is easy to forget)").Add(a);
		}
	}

	json::Value list = json::Value::MakeArray();
	for (Finding& f : findings) {
		json::Value v;
		v["check"] = f.check;
		v["issue"] = f.issue;
		v["says"] = f.says;
		v["count"] = (double) f.count;
		v["items"] = f.items;
		if (f.count > kMaxIds) v["more"] = (double) (f.count - kMaxIds);
		list.push(v);
	}
	json::Value out;
	out["issues"] = (double) findings.size();
	out["findings"] = list;
	out["document"] = facts;
	json::Value ran = json::Value::MakeArray();
	for (const char* c : {"document", "fonts", "text", "images", "links", "colors", "objects"}) if (on(c)) ran.push(c);
	out["checked"] = ran;
	json::Value thresholds;
	thresholds["minPpi"] = minPpi;
	thresholds["hairline"] = hairline;
	out["thresholds"] = thresholds;
	return out;
}

} // namespace

void AddPreflightCommands(CommandTable& t)
{
	t["document.preflight"] = {"Check the active document for print problems in one pass, changing nothing: missing fonts, overset or empty text, "
		"images under minPpi, missing linked files, hairline strokes, overprint (white overprint called out), spot colors in use, hidden art. "
		"Each finding has a count and up to 50 ids.",
		Params({{"checks", "string[] - any of document, fonts, text, images, links, colors, objects (default: all)"},
			{"minPpi", "number - lowest effective image resolution that passes (default 150)"},
			{"hairline", "number - thinnest stroke in points that passes (default 0.25)"}}),
		Preflight, false};
}

} // namespace slippy
