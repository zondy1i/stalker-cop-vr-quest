#pragma once

// Device matrices use the engine convention. GL conversion stays in the backend.
// Included after device.h; no camera is installed outside the bounded eye loop.
namespace copvr::stereo
{
struct Camera
{
    Fvector position, direction, top, right;
    Fmatrix view, project;
    void capture()
    {
        position = Device.vCameraPosition; direction = Device.vCameraDirection;
        top = Device.vCameraTop; right = Device.vCameraRight;
        view = Device.mView; project = Device.mProject;
    }
    void install() const
    {
        Device.vCameraPosition = position; Device.vCameraDirection = direction;
        Device.vCameraTop = top; Device.vCameraRight = right;
        Device.mView = view; Device.mProject = project;
        Device.mInvView.invert(view);
        Device.mFullTransform.mul(project, view);
        Device.mInvFullTransform.invert_44(Device.mFullTransform);
    }
};
inline Camera cameras[2];
inline bool active{};
inline u32 frame{};
}
