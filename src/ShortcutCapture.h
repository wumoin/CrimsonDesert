#pragma once

struct ShortcutSample {
    unsigned binding=0;
    unsigned held=0;
};

inline unsigned CountShortcutButtons(unsigned buttons) {
    unsigned count=0;
    while(buttons){buttons&=buttons-1;++count;}
    return count;
}

class ShortcutCapture {
public:
    void reset(){waitingForRelease=true;complete=false;largest={};}
    void sample(ShortcutSample current) {
        if(complete)return;
        if(waitingForRelease){waitingForRelease=current.held!=0;return;}
        if(current.held>=largest.held && current.held)largest=current;
        if(!current.held && largest.held)complete=true;
    }
    bool waiting() const {return waitingForRelease;}
    bool started() const {return largest.held!=0;}
    bool ready() const {return complete;}
    unsigned binding() const {return largest.binding;}

private:
    bool waitingForRelease=true,complete=false;
    ShortcutSample largest;
};
