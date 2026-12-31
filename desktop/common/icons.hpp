// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "workspace.hpp"
#include <initializer_list>

namespace tn::ui {
enum class Icon {
    Home, Network, Shares, Settings, Sidebar, Progress, Refresh, Add, Copy, Next,
    Phone, Computer, Clipboard, File, Folder, Account, Startup, Version, Chip, Keyboard,
    ExitNode, Lan, Bypass, Dns, Publish, Gateway, Accept, Shield, Admin, DnsConsole, IPv4, IPv6
};
inline constexpr int rowIconMinWidth=330;
inline constexpr Icon navigationIcons[]{Icon::Home,Icon::Network,Icon::Shares,Icon::Settings};
static_assert(std::size(navigationIcons)==pageCount);
constexpr Icon deviceIcon(bool mobile){return mobile?Icon::Phone:Icon::Computer;}
constexpr Icon controlIcon(Control control){
    switch(control){
    case Control::Account:return Icon::Account;
    case Control::Folder:return Icon::Folder;
    case Control::Drive:return Icon::Shares;
    case Control::Autostart:return Icon::Startup;
    case Control::AppUpdate:return Icon::Version;
    case Control::CoreUpdate:return Icon::Chip;
    case Control::Shortcut:return Icon::Keyboard;
    case Control::ExitNode:return Icon::ExitNode;
    case Control::ExitLAN:return Icon::Lan;
    case Control::BypassRoutes:return Icon::Bypass;
    case Control::AcceptDNS:return Icon::Dns;
    case Control::AdvertiseRoutes:return Icon::Publish;
    case Control::AdvertiseExit:return Icon::Gateway;
    case Control::AcceptRoutes:return Icon::Accept;
    case Control::ShieldsUp:case Control::SSH:case Control::WebClient:return Icon::Shield;
    case Control::AdminConsole:return Icon::Admin;
    case Control::DNSConsole:return Icon::DnsConsole;
    case Control::IPv4:return Icon::IPv4;
    case Control::IPv6:return Icon::IPv6;
    }
    return Icon::Settings;
}

// Both native renderers stroke the same 18-unit outlines in the current foreground color.
template<class Line,class RoundRect>
void drawIcon(Icon icon,Line line,RoundRect rect){
    struct Point {float x,y;};
    auto path=[&](std::initializer_list<Point> points){
        auto a=points.begin();
        for(auto b=a+1;b!=points.end();++b){line(a->x,a->y,b->x,b->y);a=b;}
    };
    auto circle=[&](float x,float y,float r){rect(x-r,y-r,x+r,y+r,r);};
    switch(icon){
    case Icon::Home:
        path({{1,8},{9,1.5},{17,8}});path({{3,6.5},{3,16},{7,16},{7,11},{11,11},{11,16},{15,16},{15,6.5}});break;
    case Icon::Network:
        circle(9,9,7.5);rect(6,1.5,12,16.5,3);line(2,9,16,9);break;
    case Icon::Shares:
        circle(4,9,2.5);circle(14,3.5,2.5);circle(14,14.5,2.5);
        line(6,7.7,11.8,4.7);line(6,10.3,11.8,13.3);break;
    case Icon::Settings:
        for(int y:{4,9,14}){
            int x=y==9?12:6;
            line(1.5,y,x-2,y);circle(x,y,1.8);line(x+2,y,16.5,y);
        }break;
    case Icon::Sidebar:rect(1.5,2.5,16.5,15.5,2);line(6,3,6,15);break;
    case Icon::Progress:
        rect(1.5,3,16.5,15,2);line(5,7,13,7);line(5,11,10,11);break;
    case Icon::Refresh:
        path({{2,7},{4,4},{7,2.5},{11,2.5},{14,4},{16,7}});
        path({{12,7},{16,7},{16,3}});path({{16,11},{14,14},{11,15.5},{7,15.5},{4,14},{2,11}});
        path({{2,15},{2,11},{6,11}});break;
    case Icon::Add:line(3,9,15,9);line(9,3,9,15);break;
    case Icon::Copy:rect(6,6,16.5,16.5,2);path({{3,12},{1.5,12},{1.5,1.5},{12,1.5},{12,3}});break;
    case Icon::Next:path({{7,4},{12,9},{7,14}});break;
    case Icon::Phone:rect(4,1.5,14,16.5,2);line(8,14,10,14);break;
    case Icon::Computer:rect(1.5,2.5,16.5,12.5,1.5);line(9,13,9,16);line(6,16,12,16);break;
    case Icon::Clipboard:
        rect(6,1.5,12,5,1);path({{6,3},{3,3},{3,16.5},{15,16.5},{15,3},{12,3}});
        line(6.5,9,11.5,9);line(6.5,12,10,12);break;
    case Icon::File:
        path({{10,1.5},{3.5,1.5},{3.5,16.5},{14.5,16.5},{14.5,6},{10,1.5},{10,6},{14.5,6}});
        line(7,10,11,10);line(7,13,10,13);break;
    case Icon::Folder:
        path({{1.5,6},{1.5,3},{7,3},{9,5},{15,5},{16.5,6.5},{16.5,14},{15,15.5},{3,15.5},{1.5,14},{1.5,6}});break;
    case Icon::Account:
        circle(9,5,3.25);path({{2.5,16},{3,13.5},{5,11.5},{7,11},{11,11},{13,11.5},{15,13.5},{15.5,16}});break;
    case Icon::Startup:
        line(9,1.5,9,8);path({{5,4},{2.5,7},{2.5,11.5},{5,15},{9,16},{13,15},{15.5,11.5},{15.5,7},{13,4}});break;
    case Icon::Version:
        path({{2,2},{9,2},{16.5,9.5},{9.5,16.5},{2,9},{2,2}});circle(6,6,1);break;
    case Icon::Chip:
        rect(3.5,3.5,14.5,14.5,2);rect(7,7,11,11,0.5);
        for(int i:{7,11}){line(i,1,i,3);line(i,15,i,17);line(1,i,3,i);line(15,i,17,i);}break;
    case Icon::Keyboard:
        rect(1,3,17,15,2);
        for(int x:{4,7,10,13}){line(x,6.5,x+.5,6.5);line(x,9.25,x+.5,9.25);}
        line(6,12,12,12);break;
    case Icon::ExitNode:
        circle(4,13,2.5);path({{4,10.5},{4,5},{16,5}});path({{12,1.5},{16,5},{12,8.5}});break;
    case Icon::Lan:
        rect(6,1.5,12,6,1);rect(1,12,7,16.5,1);rect(11,12,17,16.5,1);
        line(9,6,9,9);path({{4,12},{4,9},{14,9},{14,12}});break;
    case Icon::Bypass:
        path({{5,16},{5,1.5}});path({{2,5},{5,1.5},{8,5}});
        path({{5,13},{14,4},{14,9}});line(14,4,9,4);break;
    case Icon::Dns:
        for(int y:{2,10}){rect(1.5,y,16.5,y+6,1.5);line(5,y+3,6,y+3);line(11,y+3,13,y+3);}break;
    case Icon::Publish:case Icon::Accept:
        path({{2,11},{2,15.5},{16,15.5},{16,11}});line(9,2,9,11);
        if(icon==Icon::Publish)path({{5,6},{9,2},{13,6}});
        else path({{5,7},{9,11},{13,7}});
        break;
    case Icon::Gateway:
        path({{8,4},{2,4},{2,13},{16,13},{16,9}});line(6,16,12,16);line(9,13,9,16);
        path({{9,9},{16,2},{11,2}});line(16,2,16,7);break;
    case Icon::Shield:
        path({{9,1},{16,4},{15,10},{13,13.5},{9,16.5},{5,13.5},{3,10},{2,4},{9,1}});line(6,8.5,12,8.5);break;
    case Icon::Admin:
        rect(1.5,2,16.5,16,2);line(2,6,16,6);line(7,6,7,16);break;
    case Icon::DnsConsole:
        rect(1.5,2,16.5,8,1.5);line(5,5,6,5);line(11,5,13,5);
        line(2,13,8,13);circle(10,13,2);line(12,13,16,13);break;
    case Icon::IPv4:case Icon::IPv6:
        rect(1.5,2,16.5,16,2);
        if(icon==Icon::IPv4){path({{9,5},{6,10},{12,10}});line(10.5,7,10.5,13);}
        else{circle(9,10.5,2.6);path({{6.5,10},{7,7.5},{10,5}});}
        break;
    }
}
} // namespace tn::ui
