#include "ids.h"
#include "strata/exchange.h"
#include "public.sdk/source/vst/vstguieditor.h"
#include "vstgui/lib/cfileselector.h"
#include "vstgui/lib/cgraphicspath.h"
#include "vstgui/lib/events.h"
#include "vstgui/lib/platform/platformfactory.h"
#if SMTG_OS_LINUX
#include "public.sdk/source/vst/vstgui_linux_runloop_support.h"
#include "vstgui/lib/platform/linux/linuxfactory.h"
#include "vstgui/lib/platform/platform_x11.h"
#include <cstdlib>
#include <cstring>
#endif

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace strata::vst {
namespace {
using namespace VSTGUI;
using P = Param;
using Controller = Steinberg::Vst::EditController;
constexpr int width = 1060, height = 640, sidebar = 232;
constexpr CColor ink{235,236,234}, subdued{166,177,189}, amber{243,190,140}, teal{148,201,200};
constexpr CColor dark{18,22,28}, panel{26,31,38}, line{51,58,67}, active{64,53,45};
constexpr const char* pages[]{"Perform","Body","Ensemble","Kinetic","Effects","Motion","Setup","Grains","Acoustic"};
constexpr std::string_view groups[]{"Play","Body","Ensemble","Kinetic","Effects","Motion","Setup","Grains","Acoustic"};

enum class Action { Role, Program, Page, Preview, Import, Export, Slot, Copy, Bypass,
                    Knob, Slider, Step, Choice, Item };

struct Hit {
    CRect rect;
    Action action;
    int index;
};

struct Snapshot {
    int index;
    Patch patch;
};

std::string label(P p, const Patch& patch) {
    const auto& d = info(p);
    if (d.steps()) return std::string(d.choice(patch.index(p)));
    const float v = patch[p];
    char text[40];
    if (p == P::DepthA || p == P::DepthB || p == P::Pan || p == P::Sweep || (p >= P::Step1 && p <= P::Step16))
        std::snprintf(text,sizeof text,"%+.0f",v*200 - 100);
    else if (p == P::Master && v == 0)
        return "Mute";
    else if (p == P::Master)
        std::snprintf(text,sizeof text,"%+.1f dB",20.*std::log10(2*v*v));
    else if (p == P::GrainLength)
        std::snprintf(text,sizeof text,"%.0f ms",35+455*v*v);
    else if (p == P::Lookback)
        std::snprintf(text,sizeof text,"%.0f ms",5+1250*v*v);
    else if (p == P::Scatter)
        std::snprintf(text,sizeof text,"%.0f ms",860*v*v);
    else if (p == P::Glide)
        std::snprintf(text,sizeof text,"%.0f ms",900*v*v);
    else if (p == P::Predelay)
        std::snprintf(text,sizeof text,"%.0f ms",v*100);
    else if (p == P::Length)
        std::snprintf(text,sizeof text,"%.1f beats",std::exp2(4*v));
    else std::snprintf(text,sizeof text,"%.0f",v*100);
    return text;
}

// All widgets and hit boxes share a coordinate system. The UI polls only
// controller state and never touches the audio processor or its buffers.
class Panel final : public CView {
    Controller& host;
    std::vector<Hit> hits;
    std::vector<std::string_view> roles;
    int role = 0, page = 0, slot = 0;
    Snapshot current, alternate;
    bool bypass = false;
    std::array<float,2> peaks{};
    std::string status;
    P menu = P::Count;
    P hover = P::Count;
    Hit drag{{},Action::Slider,-1};
    double dragY = 0, initial = 0;
    SharedPointer<CFontDesc> title, body;

    void chooseFonts() {
        // Some DirectWrite implementations cannot substitute an unavailable
        // family. Select installed faces once, before the first paint.
        std::vector<std::string> families;
        getPlatformFactory().getAllFontFamilies([&families](const std::string& name) {
            families.push_back(name);
            return true;
        });
        auto face = [&](std::initializer_list<const char*> choices, double size) {
            for (const char* name : choices)
                if (std::find(families.begin(),families.end(),name) != families.end())
                    return owned(new CFontDesc(name,size));
            return owned(new CFontDesc(families.empty() ? *choices.begin() : families.front().c_str(),size));
        };
        body = face({"Arial","Segoe UI","Liberation Sans","DejaVu Sans","Tahoma"},12);
        title = face({"Georgia","Times New Roman","Liberation Serif","DejaVu Serif","Arial"},37);
    }

    Snapshot read() const {
        return {programIndex(host.getParamNormalized(programId)),readControls(host)};
    }

    void selectRole() {
        auto name = factory()[current.index].role;
        role = static_cast<int>(std::find(roles.begin(),roles.end(),name) - roles.begin());
    }

    void refresh() {
        for (int ch=0; ch<2; ++ch) {
            const float level = static_cast<float>(host.getParamNormalized(meterBase+ch));
            if (peaks[ch]!=level) {
                peaks[ch] = level;
                invalidRect({382,118,678,154});
            }
        }
        auto s = read();
        bool off = host.getParamNormalized(bypassId) >= .5;
        if (s.index != current.index || s.patch.values != current.patch.values || off != bypass) {
            bool changed = s.index != current.index;
            current = s;
            if (changed) selectRole();
            bypass = off;
            invalid();
        }
    }

    void edit(ParamID tag, double value) {
        host.setParamNormalized(tag,value);
        host.performEdit(tag,host.getParamNormalized(tag));
    }

    void send(ParamID tag, double value) {
        host.beginEdit(tag);
        edit(tag,value);
        host.endEdit(tag);
    }

    void apply(const Snapshot& next) {
        host.startGroupEdit();
        if (current.index != next.index)
            send(programId,programValue(next.index));
        for (int i = 0; i < parameterCount; ++i) {
            auto tag = id(static_cast<P>(i));
            if (std::abs(host.getParamNormalized(tag)-next.patch.values[i]) > 1.e-7)
                send(tag,next.patch.values[i]);
        }
        host.finishGroupEdit();
        refresh();
    }

    void exchange(bool save) {
        // A native file dialog can run a nested message loop. Retain the view
        // across it and bail out if the host has since closed the editor.
        auto keepAlive = shared(this);
        auto file = owned(CNewFileSelector::create(getFrame(),
            save ? CNewFileSelector::kSelectSaveFile : CNewFileSelector::kSelectFile));
        if (!file) { status = "File selector unavailable."; return; }
        file->setTitle(save ? "Save Strata patch" : "Open Strata patch");
        file->setDefaultExtension(CFileExtension("Strata patch","strata"));
        std::string name = factory()[current.index].name;
        if (save) file->setDefaultSaveName((name + ".strata").c_str());
        bool shown = file->runModal();
        if (!isAttached()) return;
        if (!shown) {
#if SMTG_OS_LINUX
            status = "File dialog unavailable. Install Zenity or KDialog on this system.";
#else
            status = "File dialog unavailable.";
#endif
            return;
        }
        if (!file->getNumSelectedFiles() || !file->getSelectedFile(0)) return;
        const auto* text = file->getSelectedFile(0);
        auto path = std::filesystem::path(reinterpret_cast<const char8_t*>(text));
        if (save) {
            std::ofstream out(path,std::ios::binary);
            out << encodePatch(current.patch,name);
            out.close();
            status = out ? "Patch saved." : "Could not write patch.";
        } else {
            std::ifstream in(path,std::ios::binary);
            std::array<char,16385> bytes;
            in.read(bytes.data(),bytes.size());
            Patch patch;
            if (!in.bad() && decodePatch({bytes.data(),static_cast<size_t>(in.gcount())},patch,name)) {
                apply({current.index,patch});
                status = "Imported " + name;
            } else status = "Could not read a complete Strata patch.";
        }
    }

    void finish() {
        if (drag.index < 0) return;
        host.endEdit(id(static_cast<P>(drag.index)));
        drag.index = -1;
    }

    void move(CPoint pos, bool fine) {
        P p = static_cast<P>(drag.index);
        double v;
        if (drag.action == Action::Knob || fine)
            v = initial + (dragY - pos.y) / (fine ? 1300. : 160.);
        else if (drag.action == Action::Step)
            v = (drag.rect.bottom - pos.y) / drag.rect.getHeight();
        else v = (pos.x - drag.rect.left) / drag.rect.getWidth();
        edit(id(p),std::clamp(v,0.,1.));
        refresh();
    }

    const Hit* find(CPoint pos) const {
        for (const auto& h : hits) if (h.rect.pointInside(pos)) return &h;
        return nullptr;
    }

    void add(CRect rect, Action action, int index = 0) {
        hits.push_back({rect,action,index});
    }
    static void fill(CDrawContext& c, CRect r, CColor color) {
        c.setFillColor(color);
        c.drawRect(r,kDrawFilled);
    }
    void text(CDrawContext& c, CRect r, const std::string& s, double size,
                     CColor color = ink, CHoriTxtAlign align = kCenterText, bool bold = false) {
        c.setFont(body,size,bold ? kBoldFace : kNormalFace);
        c.setFontColor(color);
        c.drawString(s.c_str(),r,align);
    }
    void button(CDrawContext& c, CRect r, const std::string& s, Action action,
                int index = 0, bool pressed = false) {
        fill(c,r,pressed ? active : CColor(36,42,51));
        text(c,r,s,12,pressed ? amber : ink);
        add(r,action,index);
    }

    void bank(CDrawContext& c) {
        fill(c,{0,0,sidebar,height},dark);
        c.setLineWidth(2);
        c.setFrameColor(amber);
        for (int i = 0; i < 3; ++i) {
            double x = 20. + i*7;
            c.drawLine({x,42},{x+12,22});
            c.drawLine({x+12,22},{x+16,29});
        }
        text(c,{66,12,213,52},"S T R A T A",19,ink,kLeftText,true);
        text(c,{18,64,180,90},"SOUND LIBRARY",11,subdued,kLeftText,true);
        text(c,{170,64,214,90},std::to_string(factory().size()),12,amber,kRightText);

        for (int i = 0; i < static_cast<int>(roles.size()); ++i) {
            const double x = 18 + (i%2)*100, y = 99 + (i/2)*34;
            button(c,{x,y,x+96,y+30},std::string(roles[i]),Action::Role,i,i == role);
        }
        fill(c,{18,252,214,253},line);
        double y = 270;
        for (int i = 0; i <= lastProgram(); ++i) {
            const auto& p = factory()[i];
            if (roles[role] != p.role) continue;
            bool selected = i == current.index;
            CRect r{10,y,222,y+42};
            if (selected) {
                fill(c,r,active);
                fill(c,{10,y+6,12,y+36},amber);
            }
            char n[16];
            std::snprintf(n,sizeof n,"%02d",i+1);
            text(c,{17,y,44,y+42},n,11,selected ? amber : subdued);
            text(c,{50,y,220,y+42},p.name,13,selected ? amber : ink,kLeftText);
            add(r,Action::Program,i);
            y += 46;
        }
        button(c,{18,568,113,600},"Import",Action::Import);
        button(c,{118,568,214,600},"Export",Action::Export);
        text(c,{18,605,214,640},"STRATA    /    " STRATA_VERSION,10,subdued,kLeftText);
    }

    void horizon(CDrawContext& c) {
        // Small analytic landscape. The spacing of the contour bands and
        // direction of the ridge change with the current program.
        fill(c,{sidebar,0,width,164},CColor(24,31,42));
        const double offset = current.index * .37;
        const double sun = 861 + 22 * std::sin(offset);
        for (int i = 6; i >= 0; --i) {
            double r = 32. + i*13;
            c.setFillColor(i ? CColor(243,172,116,9) : CColor(247,194,144));
            c.drawEllipse({sun-r,99-r,sun+r,99+r},kDrawFilled);
        }
        c.setLineWidth(1);
        for (int layer = 0; layer < 9; ++layer) {
            CDrawContext::PointList points;
            points.reserve(108);
            for (double x = 620; x <= width; x+= 4) {
                const double a = .021*x + offset + layer*.21;
                double y = 95 + layer*7.5 + 10*std::sin(a) + 5*std::sin(2.9*a) +
                            4*std::sin(.14*x+layer*.3) - 40*std::exp(-std::pow((x-993)/64,2));
                points.push_back({x,std::min(164.,y)});
            }
            points.push_back({width,164}); points.push_back({620,164});
            c.setFillColor(CColor(50-layer*4,61-layer*5,72-layer*5));
            c.setFrameColor(CColor(237,193,149,85-layer*8));
            c.drawPolygon(points,kDrawFilledAndStroked);
        }
        fill(c,{616,0,624,164},CColor(24,31,42));
        for (double x = 624; x < 808; x+=4)
            fill(c,{x,0,x+4,164},CColor(24,31,42,static_cast<uint8_t>(255*(808-x)/184)));
    }

    void heading(CDrawContext& c) {
        horizon(c);
        const auto& p = factory()[current.index];
        const bool modified = current.patch.values != p.patch.values;
        text(c,{262,14,654,40},std::string(p.role) + (modified ? "   /   Edited" : ""),
             13,amber,kLeftText,true);
        c.setFont(title);
        c.setFontColor(ink);
        c.drawString(p.name,{260,38,784,86},kLeftText);
        text(c,{262,84,832,111},p.description,12,ink,kLeftText);
        button(c,{262,120,368,150},"Audition",Action::Preview);
        for (int ch=0; ch<2; ++ch) {
            const double y = 129.+ch*8;
            const double lit = 40.+40./3.*std::log10(std::max(.001f,peaks[ch]));
            for (int i=0; i<40; ++i) {
                const double x = 390.+4.5*i;
                fill(c,{x,y,x+3.5,y+4},i>=lit ? line : (i<33 ? teal : amber));
            }
        }
        char level[22];
        auto peak=std::max(peaks[0],peaks[1]);
        if (peak>.0001f) std::snprintf(level,sizeof level,"%.1f dBFS",20.*std::log10(peak));
        else std::snprintf(level,sizeof level,"-- dBFS");
        text(c,{583,120,672,150},level,11,subdued,kLeftText);
        button(c,{818,16,856,46},"A",Action::Slot,0,slot==0);
        button(c,{858,16,896,46},"B",Action::Slot,1,slot==1);
        button(c,{900,16,956,46},slot ? "B > A" : "A > B",Action::Copy);
        button(c,{964,16,1038,46},"Bypass",Action::Bypass,0,bypass);
        fill(c,{sidebar,164,width,210},dark);
        for (int i = 0; i < 9; ++i) {
            double x = sidebar+14 + 88*i;
            CRect r{x,164,x+88,210};
            text(c,r,pages[i],13,i == page ? amber : subdued);
            if (i == page) fill(c,{x+11,208,x+77,210},amber);
            add(r,Action::Page,i);
        }
    }

    void knob(CDrawContext& c, P p, double x, double y) {
        double v = current.patch[p];
        auto pt = [&](double t, double r) {
            const double angle = (135.+270.*t)*.0174532925199433;
            return CPoint{x + r*std::cos(angle),y + r*std::sin(angle)};
        };
        c.setLineWidth(1);
        c.setFrameColor(CColor(96,106,116));
        for (int i = 0; i <= 20; ++i) c.drawLine(pt(i*.05,41),pt(i*.05,i%5 ? 43 : 47));
        c.setLineWidth(3);
        c.setFrameColor(line);
        // Keep ticks and ring aligned across backends with different arc units.
        auto ring = [&](double end) {
            auto path = owned(c.createGraphicsPath());
            if (!path) return;
            path->beginSubpath(pt(0,37));
            for (int i = 1; i < 96*end; ++i) path->addLine(pt(i/96.,37));
            path->addLine(pt(end,37));
            c.drawGraphicsPath(path,CDrawContext::kPathStroked);
        };
        ring(1.);
        c.setFrameColor(amber);
        if (v > 0) ring(v);
        c.setFillColor(CColor(13,16,22));
        c.drawEllipse({x-32,y-31,x+32,y+34},kDrawFilled);
        c.setFillColor(CColor(48,55,65));
        c.setLineWidth(1);
        c.setFrameColor(CColor(80,89,99));
        c.drawEllipse({x-30,y-30,x+30,y+30},kDrawFilledAndStroked);
        c.setFrameColor(amber);
        c.setLineWidth(2);
        c.drawLine(pt(v,17),pt(v,28));
        text(c,{x-53,y+49,x+53,y+75},info(p).name,13);
        text(c,{x-53,y+73,x+53,y+94},label(p,current.patch),12,amber);
        add({x-50,y-50,x+50,y+91},Action::Knob,static_cast<int>(p));
    }

    void slider(CDrawContext& c, P p, double x, double y, double w, CColor tint = amber) {
        const auto& d = info(p);
        const double v = current.patch[p];
        text(c,{x,y,x+w,y+22},d.name,12,ink,kLeftText);
        if (d.steps()) {
            CRect r{x,y+25,x+w,y+50};
            fill(c,r,line);
            text(c,{x+8,r.top,r.right-18,r.bottom},label(p,current.patch),12,tint,kLeftText);
            text(c,{r.right-24,r.top,r.right,r.bottom},"+",13,subdued);
            add({x,y,r.right,r.bottom},Action::Choice,static_cast<int>(p));
        } else {
            text(c,{x,y,x+w,y+22},label(p,current.patch),12,tint,kRightText);
            fill(c,{x,y+32,x+w,y+35},line);
            fill(c,{x,y+32,x+w*v,y+35},tint);
            fill(c,{x+w*v-3,y+27,x+w*v+3,y+40},tint);
            add({x,y,x+w,y+46},Action::Slider,static_cast<int>(p));
        }
    }

    void surface(CDrawContext& c) {
        fill(c,{sidebar,210,width,438},panel);
        int n = 0;
        for (int i = 0; i < parameterCount; ++i) {
            const P p = static_cast<P>(i);
            if (groups[page] != info(p).group) continue;
            if (page == 0)
                knob(c,p,313+n*111,300);
            else {
                int cols = page == 6 ? 3 : 4;
                double stride = 784./cols;
                double top = page == 5 ? 218 : (page == 2 || page == 7) ? 253 : 233;
                slider(c,p,264+(n%cols)*stride,top+(n/cols)*(page==5 ? 57 : 66),stride-28);
            }
            ++n;
        }
        if (page == 5) {
            for (int i = 0; i < 16; ++i) {
                const P p = static_cast<P>(static_cast<int>(P::Step1)+i);
                double x = 264 + i*48;
                CRect r{x,345,x+42,409};
                fill(c,r,i%4 == 0 ? line : dark);
                fill(c,{x,377,x+42,378},subdued);
                double y = r.bottom - current.patch[p]*r.getHeight();
                fill(c,{x+3,std::min(377.,y),x+39,std::max(377.,y)},amber);
                text(c,{x,410,x+42,434},std::to_string(i+1),11,subdued);
                add(r,Action::Step,static_cast<int>(p));
            }
        }
    }

    void mixer(CDrawContext& c) {
        fill(c,{sidebar,438,width,604},CColor(21,25,30));
        fill(c,{sidebar,438,width,439},line);
        fill(c,{826,438,827,604},line);
        text(c,{264,447,460,473},"LAYER MIX",11,subdued,kLeftText,true);
        for (int i = 0; i < 6; ++i) {
            const P p = static_cast<P>(static_cast<int>(P::Piano)+i);
            slider(c,p,264 + i%3*190,478+i/3*59,155,teal);
        }
        slider(c,P::Master,852,448,177);
        slider(c,P::Expression,852,500,177);
        slider(c,P::Pan,852,552,177);
        fill(c,{sidebar,604,width,height},dark);
        const auto focus = drag.index >= 0 ? static_cast<P>(drag.index) : hover;
        std::string help = focus != P::Count ? info(focus).help :
            "Drag to adjust. Hold Shift for precision. Double-click to restore the patch value.";
        text(c,{262,604,1040,height},status.empty() ? help : status,12,subdued,kLeftText);
    }

    void choices(CDrawContext& c) {
        hits.clear();
        fill(c,{0,0,width,height},CColor(0,0,0,150));
        const int count = info(menu).steps()+1;
        const int rows = count > 9 ? (count+1)/2 : count;
        const double x = count > 9 ? 420 : 520;
        const double h = 32*rows + 58, y = (height-h)*.5;
        fill(c,{x-16,y,2*646-x+16,y+h},panel);
        text(c,{x,y+6,2*646-x,y+38},info(menu).name,14,ink,kLeftText,true);
        for (int i = 0; i < count; ++i) {
            double left = x + (i/rows)*229, top = y+42+(i%rows)*32;
            button(c,{left,top,left+222,top+29},std::string(info(menu).choice(i)),
                   Action::Item,i,current.patch.index(menu)==i);
        }
    }

public:
    explicit Panel(Controller& ctl) : CView({0,0,width,height}),host(ctl),
        current(read()), alternate(current), bypass(host.getParamNormalized(bypassId)>=.5) {
        chooseFonts();
        for (auto& preset : factory())
            if (std::find(roles.begin(),roles.end(),preset.role) == roles.end())
                roles.emplace_back(preset.role);
        selectRole();
        setWantsIdle(true);
        setWantsFocus(true);
    }

    void onIdle() override { refresh(); }

    void draw(CDrawContext* context) override {
        auto& c = *context;
        c.setDrawMode(kAntiAliasing);
        hits.clear();
        bank(c);
        heading(c);
        surface(c);
        mixer(c);
        if (menu != P::Count) choices(c);
        setDirty(false);
    }

    void onMouseDownEvent(MouseDownEvent& e) override {
        if (!e.buttonState.isLeft()) return;
        finish();
        e.consumed = true;
        status.clear();
        const Hit* h = find(e.mousePosition);
        if (!h) {
            menu = P::Count;
            invalid();
            return;
        }
        auto i = h->index;
        switch (h->action) {
        case Action::Role: role = i; break;
        case Action::Program: {
            if (current.index == i) apply({i,factory()[i].patch});
            else send(programId,programValue(i));
            break;
        }
        case Action::Page: page = i; break;
        case Action::Preview:
            if (host.sendMessageID("strata.audition") != Steinberg::kResultOk)
                status = "Audition needs an active audio host.";
            break;
        case Action::Import: exchange(false); break;
        case Action::Export: exchange(true); break;
        case Action::Slot:
            if (slot != i) {
                auto old = current;
                apply(alternate);
                alternate = old;
                slot = i;
            }
            break;
        case Action::Copy:
            alternate = current;
            status = slot == 0 ? "Copied A to B." : "Copied B to A.";
            break;
        case Action::Bypass: send(bypassId,bypass ? 0 : 1); break;
        case Action::Choice: menu = static_cast<P>(i); break;
        case Action::Item:
            if (menu != P::Count) send(id(menu),double(i)/info(menu).steps());
            menu = P::Count;
            break;
        default: {
            P p = static_cast<P>(i);
            if (e.clickCount == 2) send(id(p),factory()[current.index].patch[p]);
            else {
                drag = *h;
                dragY = e.mousePosition.y;
                initial = current.patch[p];
                host.beginEdit(id(p));
                move(e.mousePosition,e.modifiers.has(ModifierKey::Shift));
            }
            break;
        }
        }
        refresh();
        invalid();
    }

    void onMouseMoveEvent(MouseMoveEvent& e) override {
        if (drag.index >= 0) {
            move(e.mousePosition,e.modifiers.has(ModifierKey::Shift));
            e.consumed = true;
        } else {
            const auto* h = find(e.mousePosition);
            P p = h && h->action >= Action::Knob && h->action <= Action::Choice ?
                static_cast<P>(h->index) : P::Count;
            if (hover != p) {
                hover = p;
                status.clear();
                invalid();
            }
        }
    }

    void onMouseUpEvent(MouseUpEvent& e) override {
        finish();
        e.consumed = true;
    }

    void onMouseCancelEvent(MouseCancelEvent& e) override {
        finish();
        e.consumed = true;
    }

    void onMouseWheelEvent(MouseWheelEvent& e) override {
        auto* h = find(e.mousePosition);
        if (!h || h->action < Action::Knob || h->action > Action::Choice) return;
        P p = static_cast<P>(h->index);
        int steps = info(p).steps();
        double delta = steps ? (e.deltaY > 0 ? 1. : -1.) / steps :
            e.deltaY * (e.modifiers.has(ModifierKey::Shift) ? .005 : .05);
        send(id(p),std::clamp(current.patch[p]+delta,0.,1.));
        refresh();
        e.consumed = true;
    }

    void onKeyboardEvent(KeyboardEvent& e) override {
        if (menu != P::Count && e.virt == VirtualKey::Escape) {
            menu = P::Count;
            invalid();
            e.consumed = true;
        }
    }

    bool removed(CView* parent) override {
        finish();
        return CView::removed(parent);
    }
};

class Editor final : public Steinberg::Vst::VSTGUIEditor {
public:
    explicit Editor(Controller& c) : Steinberg::Vst::VSTGUIEditor(&c) {
        Steinberg::ViewRect r{0,0,width,height};
        setRect(r);
        setIdleRate(33);
    }
#if SMTG_OS_LINUX
    Steinberg::tresult PLUGIN_API isPlatformTypeSupported(Steinberg::FIDString type) override {
        return type && !std::strcmp(type,Steinberg::kPlatformTypeX11EmbedWindowID) &&
            std::getenv("DISPLAY") ? Steinberg::kResultTrue : Steinberg::kResultFalse;
    }
#endif
    bool PLUGIN_API open(void* parent, const PlatformType& type) override {
        if (frame) return false;
        IPlatformFrameConfig* config = nullptr;
#if SMTG_OS_LINUX
        // X11 opens its connection only when the host supplies a run loop.
        // Some hosts expose it on the plug frame instead of the factory.
        auto* platform = getPlatformFactory().asLinuxFactory();
        if (!platform) return false;
        if (!platform->getRunLoop() && plugFrame)
            Steinberg::Linux::setupVSTGUIRunloop(plugFrame);
        X11::FrameConfig x11;
        x11.runLoop = platform->getRunLoop();
        if (!x11.runLoop) return false;
        config = &x11;
#endif
        frame = new CFrame({0,0,width,height},this);
        if (!frame->open(parent,type,config)) {
            frame->forget();
            frame = nullptr;
            return false;
        }
        frame->addView(new Panel(*getController()));
        return true;
    }
    void PLUGIN_API close() override {
        if (frame) frame->close();
        frame = nullptr;
    }
};
} // namespace

Steinberg::IPlugView* makeEditor(Steinberg::Vst::EditController& controller) {
    return new Editor(controller);
}
} // namespace strata::vst
