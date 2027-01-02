// SPDX-License-Identifier: GPL-3.0-only
#define UNICODE
#define _UNICODE
#include "Dialogs.h"
#include "DialogHost.h"
#include "DialogUi.h"
#include "AnnualReport.h"
#include "PathUtil.h"
#include "MetadataParser.h"
#include "EmbeddedCover.h"
#include "TextFile.h"
#include "UiDpi.h"
#include <commctrl.h>
#include <windowsx.h>
#include <shobjidl.h>
#include <algorithm>
#include <memory>
#include <atomic>
#include <thread>
#include <cwchar>

namespace {
using std::wstring;
using std::to_wstring;
constexpr int YearButton = 501, Refresh = 502, Canvas = 503;
constexpr UINT ArtReady = WM_APP + 193;
constexpr wchar_t ClassName[] = L"MusicPlayerAnnualReport";

wstring Wide(const std::string& s) { return {s.begin(),s.end()}; }
wstring Duration(double value,bool exact=false) {
    int n = int(value+0.5);
    if (n < 60) return to_wstring(n)+L" 秒";
    if (n < 3600) return to_wstring(n/60)+L" 分 "+to_wstring(n%60)+L" 秒";
    auto result=to_wstring(n/3600)+L" 小时 "+to_wstring(n/60%60)+L" 分";
    if (exact) result+=L" "+to_wstring(n%60)+L" 秒";
    return result;
}
wstring Percent(const AnnualReport& r) {
    wchar_t s[32];
    swprintf(s,32,L"%.1f%%",r.Percent());
    return s;
}
struct Cover {
    std::atomic<HBITMAP> image{};
    std::atomic<bool> ready{false};
    wstring title, artist;
    ~Cover() { if (auto b=image.load()) DeleteObject(b); }
};
struct ReportWindow {
    StatsData data;
    HWND window{}, year{}, refresh{}, close{}, body{};
    HWND tip{};
    wstring tooltip;
    std::vector<std::pair<RECT,wstring>> titles;
    HFONT buttonFont{};
    HFONT fonts[4]{};
    int dpi=0, scroll=0, height=0, hover=-1, focus=-1, wheel=0;
    std::vector<RECT> cells;
    AnnualReport report;
    std::shared_ptr<Cover> cover;
    ~ReportWindow() {
        for (auto& font : fonts) DialogUi::DestroyFont(font);
        DialogUi::DestroyFont(buttonFont);
    }
    void SetFonts(int value) {
        if (dpi==value) return;
        dpi=value;
        const int size[]={13,15,19,26};
        for(int i=0;i<4;++i) {
            DialogUi::DestroyFont(fonts[i]);
            fonts[i]=DialogUi::CreateFontPx(UiDpi(dpi)(size[i]),i>=2);
        }
    }
    bool ShowSongs() const { return report.fullPlays && !report.top.empty(); }
    void LoadCover() {
        cover.reset();
        if (!ShowSongs()) return;
        auto path=report.top.front().path;
        if (path.size()<3 || path[1]!=L':' || path[2]!=L'\\') return;
        cover=std::make_shared<Cover>();
        // The worker owns only its result. A stale notification can only request a repaint.
        try {
            std::thread([weak=std::weak_ptr<Cover>(cover),path,target=body] {
                if (GetDriveTypeW(path.substr(0,3).c_str())!=DRIVE_FIXED) return;
                if (FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED))) return;
                IShellItemImageFactory* factory=nullptr;
                HBITMAP art=weak.expired() ? nullptr : LoadEmbeddedCover(path,160);
                if (!art && !weak.expired() && SUCCEEDED(SHCreateItemFromParsingName(path.c_str(),nullptr,IID_PPV_ARGS(&factory)))) {
                    factory->GetImage({160,160},SIIGBF_THUMBNAILONLY,&art);
                    factory->Release();
                }
                if (auto slot=weak.lock()) {
                    slot->image.store(art);
                    MetadataParser::TrackTags tags;
                    MetadataParser::ParseFileTags(path,tags);
                    slot->title=Utf8OrAnsiToWide(tags.title);
                    slot->artist=Utf8OrAnsiToWide(tags.artist);
                    slot->ready.store(true);
                    slot.reset();
                    if (!weak.expired()) PostMessageW(target,ArtReady,0,0);
                } else if (art) DeleteObject(art);
                CoUninitialize();
            }).detach();
        } catch (const std::system_error&) { cover.reset(); }
    }
};

// Measure and paint with the same coordinates. Only the visible client area is buffered.
struct Page {
    ReportWindow& w;
    const AnnualReport& r;
    UiDpi px;
    const Theme::Palette& p;
    HDC dc;
    int width, left, span, y=20;
    Page(ReportWindow& win,HDC dest,int clientWidth)
        :w(win),r(win.report),px(win.dpi),p(Theme::Current()),dc(dest),
         width(px.logical(clientWidth)),left((std::max)(20,(width-1020)/2)),span(width-2*left) {}

    RECT Rect(int x,int top,int dx,int dy) const {
        return px.rect({x,top,x+dx,top+dy});
    }
    void Box(int x,int top,int dx,int dy,COLORREF color,int radius=10) {
        if (!dc) return;
        auto rc=Rect(x,top,dx,dy);
        if (!RectVisible(dc,&rc)) return;
        SetDCBrushColor(dc,color);
        RoundRect(dc,rc.left,rc.top,rc.right,rc.bottom,px(radius*2),px(radius*2));
    }
    void Text(int x,int top,int dx,int dy,const wstring& str,int font,COLORREF color,UINT align=DT_LEFT) {
        if (!dc) return;
        auto rc=Rect(x,top,dx,dy);
        if (!RectVisible(dc,&rc)) return;
        SelectObject(dc,w.fonts[font]);
        SetTextColor(dc,color);
        DrawTextW(dc,str.c_str(),-1,&rc,align|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
    }
    void Heading(const wstring& title) {
        Text(left,y,span,34,title,2,p.text);
        y+=42;
    }
    void SongName(int x,int top,int dx,int dy,const wstring& title,int font,COLORREF color) {
        if (dc) w.titles.emplace_back(Rect(x,top,dx,dy),title);
        Text(x,top,dx,dy,title,font,color);
    }
    void Note(const wstring& line,COLORREF color) {
        Text(left,y,span,24,line,0,color);
        y+=24;
    }
    void Summary() {
        const bool complete=r.fullTime && r.fullPlays;
        const bool available=!r.timeError && r.from<=r.until;
        Box(left,y,span,136,Theme::Blend(p.surface,p.accent,0.12),16);
        Text(left+22,y+12,span-44,28,complete?L"年度听歌时长":L"回顾期间听歌时长",1,p.accentOnSurface);
        Text(left+22,y+40,span-44,46,r.active?Duration(r.seconds):L"暂无听歌时长记录",3,p.text);
        Text(left+22,y+91,span-44,26,available?Wide(r.from)+L"  至  "+Wide(r.until)+
             L"    ·    "+to_wstring(r.active)+L" 天有音乐相伴":L"本年暂无可用的时长数据",1,p.textSecondary);
        y+=148;
        using Metric=std::pair<wstring,wstring>;
        std::vector<Metric> metrics;
        if (available) {
            metrics.push_back({L"听歌日平均时长",r.active?Duration(r.Average(),true):L"—"});
            metrics.push_back({L"最长连续听歌",to_wstring(r.longest)+L" 天"});
            metrics.push_back({r.ongoing?L"当前连续听歌":L"年末连续听歌",to_wstring(r.current)+L" 天"});
            if (r.fullTime) metrics.push_back({L"年度听歌日占比",Percent(r)+L"  ·  "+to_wstring(r.active)+L"/"+to_wstring(r.elapsed)});
        }
        if (r.fullPlays) {
            metrics.push_back({L"有效播放",r.plays?to_wstring(r.plays)+L" 次":L"暂无记录"});
            metrics.push_back({L"不同歌曲",r.distinct?to_wstring(r.distinct)+L" 首":L"暂无记录"});
        }
        int cols=span>=660 && metrics.size()!=4?3:2;
        for (int i=0;i<int(metrics.size());++i) {
            int x=left+(span+10)*(i%cols)/cols, top=y+i/cols*88, dx=(span+10)/cols-10;
            Box(x,top,dx,78,p.surface);
            Text(x+14,top+7,dx-28,24,metrics[i].first,0,p.textSecondary);
            Text(x+14,top+32,dx-28,36,metrics[i].second,2,p.text);
        }
        y+=int((metrics.size()+cols-1)/cols)*88;
        if (!r.fullPlays && !r.playError) Note(L"本年有效播放记录覆盖不完整，暂不评选年度单曲和歌曲排行。",p.textSecondary);
        if (r.timeError || r.playError) Note((r.timeError?wstring(L"听歌时长读取失败。"):L"")+
            (r.playError?wstring(L"有效播放数据不可用。"):L""),p.danger);
        if (r.excluded || r.partial) Note(L"仅统计可用记录。排除异常时长 "+to_wstring(r.excluded)+
            L" 天"+(r.partial?L"，另有格式异常记录。":L"。"),p.danger);
        if (w.data.coverage->unsaved) Note(L"统计起始日期未能保存，本次按可用记录推定。",p.danger);
        y+=12;
    }
    bool LongDays() const { return r.Average()>=3600; }
    COLORREF Heat(const AnnualReport::Day& day) const {
        using D=AnnualReport::Day;
        if (day.state==D::Invalid) return p.danger;
        if (day.state==D::Outside) return p.textDisabled;
        if (day.state==D::Future) return p.surfaceAlt;
        if (day.state==D::Empty) return p.divider;
        if (LongDays()) {
            double hours=day.seconds/3600;
            return Theme::Blend(p.surface,p.accent,
                hours<1?.2:hours<4?.34:hours<8?.49:hours<10?.64:hours<12?.82:1);
        }
        return Theme::Blend(p.surface,p.accent,day.seconds<900?.28:day.seconds<1800?.5:day.seconds<3600?.73:1);
    }
    void Calendar() {
        Heading(L"听歌日历");
        using D=AnnualReport::Day;
        if (!dc) w.cells.resize(r.days.size());
        // A full row has up to 54 weeks. Narrow views use two half-years.
        const int usable=span-68;
        const bool split=usable/54<13;
        const int blocks=split?2:1;
        int start=0;
        for (int block=0;block<blocks;block++) {
            int end=start;
            while (end<int(r.days.size()) && r.days[end].month<=(split?6*(block+1):12)) ++end;
            int offset=r.days[start].weekday;
            int step=(std::min)(22,usable/((end-start+offset+6)/7));
            Box(left,y,span,7*step+56,p.surface);
            for (int row=0;row<7;row+=2)
                Text(left+9,y+36+row*step-4,32,step+8,wstring(1,L"一二三四五六日"[row]),0,p.textSecondary,DT_CENTER);
            for(int i=start;i<end;++i) {
                auto& day=r.days[i];
                int x=left+48+((i-start+offset)/7)*step, top=y+36+day.weekday*step;
                if (day.day==1) Text(x,y+5,45,26,to_wstring(day.month)+L"月",0,p.textSecondary);
                if (!dc) w.cells[i]=Rect(x,top,step,step);
                if (i==w.hover || (w.hover<0 && i==w.focus && GetFocus()==w.body))
                    Box(x-1,top-1,step+1,step+1,p.text,3);
                Box(x+1,top+1,step-3,step-3,Heat(day),2);
            }
            y+=7*step+64;
            start=end;
        }
        int idx=w.hover>=0?w.hover:(GetFocus()==w.body?w.focus:-1);
        if (idx>=0 && idx<int(r.days.size())) {
            const auto& day=r.days[idx];
            const wchar_t* states[]={L"未纳入统计",L"尚未到来",L"无听歌记录",L"",L"异常时长，已排除"};
            Note(Wide(day.date)+L"   周"+wstring(1,L"一二三四五六日"[day.weekday])+L"    "+
                (day.state==D::Recorded?Duration(day.seconds):states[day.state]),p.accentOnSurface);
        } else Note(L"悬停查看日期与时长，点击后可用方向键逐日浏览。",p.textSecondary);
        Note(LongDays()?L"由浅至深（小时）：小于 1、1–4、4–8、8–10、10–12、12 及以上":
             L"颜色由浅至深：不足 15 分钟、15–30 分钟、30–60 分钟、1 小时以上",p.textSecondary);
        Note(L"深灰为未纳入统计，红色为异常日期。",p.textSecondary);
        if (r.peak>=0) Note(L"听歌最久的一天   "+Wide(r.days[r.peak].date)+L"    "+Duration(r.days[r.peak].seconds),p.text);
        y+=14;
    }
    void Months() {
        Heading(L"十二个月的音乐足迹");
        double max=r.bestMonth<0?0:r.months[r.bestMonth].seconds;
        Box(left,y,span,12*34+22,p.surface);
        y+=11;
        bool titles=w.ShowSongs();
        int track=(titles?span*55/100:span)-204;
        for(int i=0;i<12;i++,y+=34) {
            const auto& month=r.months[i];
            Text(left+10,y,44,34,to_wstring(i+1)+L"月",0,p.textSecondary,DT_RIGHT);
            Box(left+66,y+12,track,10,p.surfaceAlt,4);
            if (month.seconds>0 && max>0)
                Box(left+66,y+12,(std::max)(3,int(track*month.seconds/max)),10,p.accent,4);
            bool future=r.ongoing && i+1>std::stoi(r.today.substr(5,2));
            Text(left+track+78,y,126,34,month.seconds?Duration(month.seconds):
                 future?L"尚未到来":month.covered?L"暂无记录":L"未纳入统计",0,p.text);
            if (titles && !month.favorite.empty()) SongName(left+track+205,y,span-track-220,34,
                PathUtil::DisplayName(month.favorite),0,p.textSecondary);
        }
        y+=18;
        if (r.fullTime && r.bestMonth>=0)
            Note(L"最活跃月份   "+to_wstring(r.bestMonth+1)+L" 月    "+Duration(max),p.text);
        if (titles) Note(L"右侧为各月有效播放次数最多的歌曲。",p.textSecondary);
        y+=14;
    }
    void Favorites() {
        if (!w.ShowSongs()) return;
        Heading(r.tied?L"年度单曲  ·  并列第一":L"年度单曲");
        Box(left,y,span,106,p.surface);
        Box(left+13,y+13,80,80,p.accentSoft,10);
        auto image=w.cover?w.cover->image.load():nullptr;
        if (dc && image) {
            BITMAP bm{};
            GetObject(image,sizeof(bm),&bm);
            HDC src=CreateCompatibleDC(dc);
            auto prev=SelectObject(src,image);
            SetStretchBltMode(dc,HALFTONE);
            StretchBlt(dc,px(left+13),px(y+13),px(80),px(80),src,0,0,bm.bmWidth,bm.bmHeight,SRCCOPY);
            SelectObject(src,prev);
            DeleteDC(src);
        } else Text(left+13,y+13,80,80,L"♫",3,p.accentOnSurface,DT_CENTER);
        const auto& song=r.top.front();
        bool ready=w.cover && w.cover->ready.load();
        auto title=ready && !w.cover->title.empty()?w.cover->title:PathUtil::DisplayName(song.path);
        bool artist=ready && !w.cover->artist.empty();
        SongName(left+112,y+(artist?6:15),span-134,36,title,2,p.text);
        if (artist) SongName(left+112,y+42,span-134,23,w.cover->artist,0,p.textSecondary);
        Text(left+112,y+(artist?65:54),span-134,32,to_wstring(song.days)+L" 天听过    ·    有效播放 "+
             to_wstring(song.count)+L" 次",1,p.accentOnSurface);
        y+=128;
        Heading(L"年度常听排行");
        int rank=0;
        for(const auto& s:r.top) {
            Box(left,y,span,40,p.surface,5);
            Text(left,y,50,40,to_wstring(++rank),1,p.accentOnSurface,DT_CENTER);
            SongName(left+54,y,span-220,40,PathUtil::DisplayName(s.path),1,p.text);
            Text(left+span-158,y,142,40,to_wstring(s.count)+L" 次",1,p.textSecondary,DT_RIGHT);
            y+=44;
        }
        y+=16;
    }
    void Render() {
        Summary();
        if (!r.timeError && r.from<=r.until) Calendar();
        else if (!dc) w.cells.clear();
        Favorites();
        if (r.active || w.ShowSongs()) Months();
        Heading(L"关于这份回顾");
        if (r.active) Note(L"在 "+to_wstring(r.active)+L" 个听歌日里，你共听了 "+Duration(r.seconds)+L"。",p.text);
        if (w.ShowSongs()) Note(L"共 "+to_wstring(r.distinct)+L" 首歌，累计有效播放 "+to_wstring(r.plays)+L" 次。",p.text);
        if (!r.active && !w.ShowSongs() && r.years.size()>1) Note(L"点击顶部年份按钮，可选择其他年份。",p.text);
        auto& c=*w.data.coverage;
        Note(L"时长纳入起点  "+Wide(c.listeningHistoryReliableSince)+L"    ·    有效播放起点  "+Wide(c.validPlayReliableSince),p.textSecondary);
        if (c.inferred) Note(L"旧版起点由历史记录推定，修复前的时长和无日期的次数未计入。",p.textSecondary);
        Note(L"数据截至 "+r.timestamp+L"，正在播放的内容可能尚未全部计入。",p.textSecondary);
        y+=32;
    }
};

void Tip(ReportWindow& w,const wstring& label) {
    if (!w.tip || w.tooltip==label) return;
    w.tooltip=label;
    TOOLINFOW tool{sizeof(tool)};
    tool.hwnd=w.body;
    tool.uId=1;
    tool.uFlags=TTF_TRACK|TTF_ABSOLUTE;
    tool.lpszText=w.tooltip.data();
    if (!label.empty()) {
        POINT pt{};
        GetCursorPos(&pt);
        SendMessageW(w.tip,TTM_UPDATETIPTEXTW,0,(LPARAM)&tool);
        SendMessageW(w.tip,TTM_TRACKPOSITION,0,MAKELPARAM(pt.x+12,pt.y+22));
    }
    SendMessageW(w.tip,TTM_TRACKACTIVATE,!label.empty(),(LPARAM)&tool);
}

void Scroll(ReportWindow& w,int pos) {
    Tip(w,L"");
    RECT rc{};
    GetClientRect(w.body,&rc);
    w.scroll=std::clamp(pos,0,(std::max)(0,w.height-int(rc.bottom)));
    SCROLLINFO si{sizeof(si),SIF_PAGE|SIF_POS|SIF_RANGE|SIF_DISABLENOSCROLL,
                  0,w.height-1,UINT(rc.bottom),w.scroll};
    SetScrollInfo(w.body,SB_VERT,&si,TRUE);
    w.hover=-1;
    InvalidateRect(w.body,nullptr,FALSE);
}

void Layout(ReportWindow& w) {
    UiDpi px=UiDpi::For(w.window);
    w.SetFonts(px.value);
    RECT rc{};
    GetClientRect(w.window,&rc);
    int width=px.logical(rc.right);
    MoveDialogControl(w.year,width-300,14,108,34,TRUE);
    MoveDialogControl(w.refresh,width-184,14,78,34,TRUE);
    MoveDialogControl(w.close,width-98,14,78,34,TRUE);
    MoveWindow(w.body,0,px(62),rc.right,(std::max)(1,int(rc.bottom)-px(62)),FALSE);
    GetClientRect(w.body,&rc);
    Page page(w,nullptr,rc.right);
    page.Render();
    w.height=px(page.y);
    Scroll(w,w.scroll);
    InvalidateRect(w.window,nullptr,FALSE);
}

void RefreshReport(ReportWindow& w,int year) {
    auto report=AnnualReport::Build(*w.data.history,*w.data.plays,*w.data.coverage,year,time(nullptr));
    if (report.year!=w.report.year) w.scroll=0;
    w.report=std::move(report);
    w.focus=-1;
    w.LoadCover();
    auto label=to_wstring(w.report.year)+L" 年  ▾";
    SetWindowTextW(w.year,label.c_str());
    Layout(w);
}

void PaintBody(ReportWindow& w) {
    PAINTSTRUCT ps{};
    HDC target=BeginPaint(w.body,&ps);
    RECT rc{};
    GetClientRect(w.body,&rc);
    int width=rc.right, height=ps.rcPaint.bottom-ps.rcPaint.top;
    if (width>0 && height>0) {
        HDC buffer=CreateCompatibleDC(target);
        auto bmp=CreateCompatibleBitmap(target,width,height);
        HDC dc=buffer && bmp?buffer:target;
        int old=SaveDC(dc);
        if (dc==buffer) SelectObject(dc,bmp);
        int top=dc==buffer?ps.rcPaint.top:0;
        SetViewportOrgEx(dc,0,-top,nullptr);
        DialogUi::FillBackground(dc,rc,Theme::Current().surfaceAlt);
        SetViewportOrgEx(dc,0,-top-w.scroll,nullptr);
        SelectObject(dc,GetStockObject(NULL_PEN));
        SelectObject(dc,GetStockObject(DC_BRUSH));
        SetBkMode(dc,TRANSPARENT);
        w.titles.clear();
        Page(w,dc,width).Render();
        if (dc==buffer) {
            SetViewportOrgEx(dc,0,0,nullptr);
            BitBlt(target,0,top,width,height,dc,0,0,SRCCOPY);
        }
        RestoreDC(dc,old);
        if (bmp) DeleteObject(bmp);
        if (buffer) DeleteDC(buffer);
    }
    EndPaint(w.body,&ps);
}

LRESULT CALLBACK BodyProc(HWND h,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR ptr) {
    auto& w=*reinterpret_cast<ReportWindow*>(ptr);
    UiDpi px(w.dpi);
    RECT rc{};
    GetClientRect(h,&rc);
    int page=(std::max)(px(48),int(rc.bottom)-px(36));
    switch(msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: PaintBody(w); return 0;
    case ArtReady: case WM_SETFOCUS: case WM_KILLFOCUS:
        InvalidateRect(h,nullptr,FALSE); return 0;
    case WM_MOUSEWHEEL:
        w.wheel+=GET_WHEEL_DELTA_WPARAM(wp);
        Scroll(w,w.scroll-px(66)*w.wheel/WHEEL_DELTA);
        w.wheel=0;
        return 0;
    case WM_VSCROLL: {
        SCROLLINFO si{sizeof(si),SIF_TRACKPOS};
        GetScrollInfo(h,SB_VERT,&si);
        switch(LOWORD(wp)) {
        case SB_TOP: Scroll(w,0); break;
        case SB_BOTTOM: Scroll(w,w.height); break;
        case SB_LINEUP: Scroll(w,w.scroll-px(28)); break;
        case SB_LINEDOWN: Scroll(w,w.scroll+px(28)); break;
        case SB_PAGEUP: Scroll(w,w.scroll-page); break;
        case SB_PAGEDOWN: Scroll(w,w.scroll+page); break;
        case SB_THUMBPOSITION: case SB_THUMBTRACK: Scroll(w,si.nTrackPos); break;
        }
        return 0;
    }
    case WM_MOUSEMOVE: case WM_LBUTTONDOWN: {
        POINT pt{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)+w.scroll};
        int hit=-1;
        for (int i=0;i<int(w.cells.size());++i)
            if (PtInRect(&w.cells[i],pt)) { hit=i; break; }
        if (msg==WM_LBUTTONDOWN) { w.focus=hit; SetFocus(h); }
        wstring label;
        for (const auto& [rect,text]:w.titles) if (PtInRect(&rect,pt)) { label=text; break; }
        if (hit>=0) {
            const auto& d=w.report.days[hit];
            const wchar_t* state[]={L"未纳入统计",L"尚未到来",L"无听歌记录",L"",L"异常时长，已排除"};
            label=Wide(d.date)+L"   "+(d.state==AnnualReport::Day::Recorded?Duration(d.seconds,true):state[d.state]);
        }
        if (hit!=w.hover || msg==WM_LBUTTONDOWN || label!=w.tooltip) {
            Tip(w,label);
            w.hover=hit;
            TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,h,0};
            TrackMouseEvent(&track);
            InvalidateRect(h,nullptr,FALSE);
        }
        return 0;
    }
    case WM_MOUSELEAVE: Tip(w,L""); w.hover=-1; InvalidateRect(h,nullptr,FALSE); return 0;
    case WM_KEYDOWN:
        switch(wp) {
        case VK_HOME: Scroll(w,0); return 0;
        case VK_END: Scroll(w,w.height); return 0;
        case VK_PRIOR: Scroll(w,w.scroll-page); return 0;
        case VK_NEXT: Scroll(w,w.scroll+page); return 0;
        case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN: {
            if (w.cells.empty()) { Scroll(w,w.scroll+(wp==VK_UP?-1:1)*px(36)); return 0; }
            int delta=wp==VK_UP?-1:wp==VK_DOWN?1:wp==VK_LEFT?-7:7;
            w.focus=w.focus<0?0:std::clamp(w.focus+delta,0,int(w.cells.size())-1);
            const auto& cell=w.cells[w.focus];
            int pos=w.scroll;
            if (cell.top<pos+px(40) || cell.bottom>pos+rc.bottom-px(50))
                pos=cell.top-rc.bottom/2;
            Scroll(w,pos);
            return 0;
        }
        }
        break;
    case WM_NCDESTROY: RemoveWindowSubclass(h,BodyProc,id); break;
    }
    return DefSubclassProc(h,msg,wp,lp);
}

LRESULT CALLBACK ReportProc(HWND h,UINT msg,WPARAM wp,LPARAM lp) {
    auto* ctx=reinterpret_cast<ReportWindow*>(GetWindowLongPtrW(h,GWLP_USERDATA));
    if (!ctx || !ctx->body) return DefWindowProcW(h,msg,wp,lp);
    auto& w=*ctx;
    UiDpi px=UiDpi::For(h);
    switch(msg) {
    case WM_GETMINMAXINFO: {
        auto* m=reinterpret_cast<MINMAXINFO*>(lp);
        m->ptMinTrackSize={px(590),px(450)};
        return 0;
    }
    case WM_SIZE: if(wp!=SIZE_MINIMIZED) Layout(w); return 0;
    case WM_ERASEBKGND: return 1;
    case Theme::kMsgThemeChanged:
        RedrawWindow(h,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN); return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        auto dc=BeginPaint(h,&ps);
        DialogUi::PaintDialogBackground(h,dc);
        auto old=SelectObject(dc,w.fonts[2]);
        SetBkMode(dc,TRANSPARENT);
        SetTextColor(dc,Theme::Current().text);
        RECT rc=px.rect({22,0,256,62});
        DrawTextW(dc,w.report.fullTime&&w.report.fullPlays?L"年度听歌报告":L"听歌回顾",-1,&rc,DT_VCENTER|DT_SINGLELINE);
        SelectObject(dc,old);
        EndPaint(h,&ps);
        return 0;
    }
    case WM_DRAWITEM: DialogUi::DrawButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lp)); return TRUE;
    case WM_CLOSE: CloseModelessDialog(h); return 0;
    case WM_MOUSEWHEEL: return SendMessageW(w.body,msg,wp,lp);
    case WM_COMMAND:
        switch(LOWORD(wp)) {
        case IDCANCEL: CloseModelessDialog(h); return 0;
        case Refresh: RefreshReport(w,w.report.year); return 0;
        case YearButton: {
            HMENU menu=CreatePopupMenu();
            for(int y:w.report.years)
                AppendMenuW(menu,MF_STRING|(y==w.report.year?MF_CHECKED:0),y,(to_wstring(y)+L" 年").c_str());
            RECT rc{};
            GetWindowRect(w.year,&rc);
            int y=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY,rc.left,rc.bottom,0,h,nullptr);
            DestroyMenu(menu);
            if (y && IsWindow(h)) RefreshReport(w,y);
            return 0;
        }
        }
        break;
    case WM_NCDESTROY:
        SetWindowLongPtrW(h,GWLP_USERDATA,0);
        delete ctx;
        break;
    }
    return DefWindowProcW(h,msg,wp,lp);
}
} // namespace

void ShowAnnualReport(HINSTANCE instance,HWND owner,const StatsData& data) {
    if (!data.history || !data.plays || !data.coverage) return;
    HWND existing=GetWindow(owner,GW_ENABLEDPOPUP);
    wchar_t name[64]{};
    if (existing && GetWindow(existing,GW_OWNER)==owner && GetClassNameW(existing,name,64) &&
        wcscmp(name,ClassName)==0) {
        if (IsIconic(existing)) ShowWindow(existing,SW_RESTORE);
        SetForegroundWindow(existing);
        return;
    }
    auto* ctx=new ReportWindow{};
    ctx->data=data;
    DialogWindowSpec spec{instance,owner,ClassName,L"年度报告",ReportProc,880,760,
        WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,nullptr,ctx};
    auto h=CreateDialogWindow(spec);
    if (!h) { delete ctx; return; }
    ctx->window=h;
    ctx->buttonFont=DialogUi::CreateFontPx(14);
    auto button=[&](int id,const wchar_t* label) {
        return DialogUi::CreateButton(h,instance,label,id,0,0,80,34,DialogUi::KindPush,ctx->buttonFont);
    };
    ctx->year=button(YearButton,L"年份");
    ctx->refresh=button(Refresh,L"刷新");
    ctx->close=button(IDCANCEL,L"关闭");
    ctx->body=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_VSCROLL|SS_NOTIFY,
                              0,0,1,1,h,(HMENU)Canvas,instance,nullptr);
    if (!ctx->body) { DestroyWindow(h); delete ctx; return; }
    SetWindowSubclass(ctx->body,BodyProc,1,reinterpret_cast<DWORD_PTR>(ctx));
    ctx->tip=CreateWindowExW(WS_EX_TOPMOST|WS_EX_NOACTIVATE,TOOLTIPS_CLASSW,nullptr,
        WS_POPUP|TTS_NOPREFIX|TTS_ALWAYSTIP,0,0,0,0,h,nullptr,instance,nullptr);
    if (ctx->tip) {
        TOOLINFOW tool{sizeof(tool)};
        tool.hwnd=ctx->body;
        tool.uId=1;
        tool.uFlags=TTF_TRACK|TTF_ABSOLUTE;
        tool.lpszText=ctx->tooltip.data();
        SendMessageW(ctx->tip,TTM_ADDTOOLW,0,(LPARAM)&tool);
        SendMessageW(ctx->tip,TTM_SETMAXTIPWIDTH,0,UiDpi::For(h)(460));
    }
    RefreshReport(*ctx,0);
    InitDialogDpi(h,true);
    ShowWindow(h,SW_SHOW);
    SetFocus(ctx->body);
}
