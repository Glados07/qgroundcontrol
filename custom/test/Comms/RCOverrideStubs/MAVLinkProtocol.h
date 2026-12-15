#pragma once

class MAVLinkProtocol
{
public:
    static MAVLinkProtocol *instance() { static MAVLinkProtocol protocol; return &protocol; }
    int getSystemId() const { return 243; }
    static int getComponentId() { return 190; }
};
