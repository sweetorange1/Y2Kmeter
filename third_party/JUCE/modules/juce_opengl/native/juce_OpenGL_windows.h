/*
  ==============================================================================

   This file is part of the JUCE framework.
   Copyright (c) Raw Material Software Limited

   JUCE is an open source framework subject to commercial or open source
   licensing.

   By downloading, installing, or using the JUCE framework, or combining the
   JUCE framework with any other source code, object code, content or any other
   copyrightable work, you agree to the terms of the JUCE End User Licence
   Agreement, and all incorporated terms including the JUCE Privacy Policy and
   the JUCE Website Terms of Service, as applicable, which will bind you. If you
   do not agree to the terms of these agreements, we will not license the JUCE
   framework to you, and you must discontinue the installation or download
   process and cease use of the JUCE framework.

   JUCE End User Licence Agreement: https://juce.com/legal/juce-8-licence/
   JUCE Privacy Policy: https://juce.com/juce-privacy-policy
   JUCE Website Terms of Service: https://juce.com/juce-website-terms-of-service/

   Or:

   You may also use this code under the terms of the AGPLv3:
   https://www.gnu.org/licenses/agpl-3.0.en.html

   THE JUCE FRAMEWORK IS PROVIDED "AS IS" WITHOUT ANY WARRANTY, AND ALL
   WARRANTIES, WHETHER EXPRESSED OR IMPLIED, INCLUDING WARRANTY OF
   MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE, ARE DISCLAIMED.

  ==============================================================================
*/

namespace juce
{

extern ComponentPeer* createNonRepaintingEmbeddedWindowsPeer (Component&, Component* parent);

//==============================================================================
// Y2Kmeter patch: Zero-copy OpenGL -> Direct3D 11 + DirectComposition presenter
//   with DXGI_ALPHA_MODE_PREMULTIPLIED (via WGL_NV_DX_interop on NVIDIA/AMD/Intel,
//   with automatic glReadPixels->D3D11 fallback on VMs/WARP).
//   Eliminates opaque black backgrounds caused by NVIDIA "Prefer layered on DXGI
//   Swapchain" / Optimus / AMD WGL drivers while keeping full 60-240 FPS GPU GL.
class WinDCompGlPresenter
{
public:
    WinDCompGlPresenter() = default;
    ~WinDCompGlPresenter() { jassert (glCompFbo == 0 && hInteropDev == nullptr); }

    // [Y2Kmeter patch] Y2K.SwapChainFreeDCompSurface: optional swapchain-free IDCompositionSurface
    //   presentation mode for secondary floating OpenGL windows when Steam GameOverlayRenderer64.dll
    //   is active (zero SwapBuffers, zero CreateSwapChain*, zero IDXGISwapChain::Present*).
    GLuint beginFrame (HWND targetHwnd, int width, int height, bool needDepthStencil,
                       bool swapChainFree = false, bool wantPremulAlpha = true)
    {
        if (targetHwnd == nullptr || width <= 0 || height <= 0)
            return 0;

        if (! ensureD3DAndDComp (targetHwnd, width, height, swapChainFree, wantPremulAlpha))
            return 0;

        if (! ensureGlCompFbo (width, height, needDepthStencil))
            return 0;

        if (! curSwapChainFree
            && ! visualAttached && dcompTarget != nullptr && dcompVisual != nullptr && dcompDevice != nullptr)
        {
            dcompVisual->SetContent (swapChain.Get());
            dcompTarget->SetRoot (dcompVisual.Get());
            if (SUCCEEDED (dcompDevice->Commit()))
                visualAttached = true;
        }

        return glCompFbo;
    }

    GLuint ensureFallbackGlCompFbo (int width, int height, bool needDepthStencil)
    {
        if (width <= 0 || height <= 0)
            return 0;
        detachVisual();
        return ensureGlCompFbo (width, height, needDepthStencil) ? glCompFbo : 0;
    }

    bool presentGdiFallback (HWND gdiTargetHwnd, int dstX, int dstY)
    {
        if (gdiTargetHwnd == nullptr || ! IsWindow (gdiTargetHwnd)
            || glCompFbo == 0 || compFboW <= 0 || compFboH <= 0)
            return false;

        const size_t rowBytes   = (size_t) compFboW * 4u;
        const size_t totalBytes = rowBytes * (size_t) compFboH;
        cpuReadScratch.resize (totalBytes);

        glBindBuffer (GL_PIXEL_PACK_BUFFER, 0);
        glBindFramebuffer (GL_READ_FRAMEBUFFER, glCompFbo);
        glPixelStorei (GL_PACK_ALIGNMENT, 1);
        constexpr GLenum kGlBgra = 0x80E1; // GL_BGRA
        glReadPixels (0, 0, compFboW, compFboH, kGlBgra, GL_UNSIGNED_BYTE, cpuReadScratch.data());
        glBindFramebuffer (GL_READ_FRAMEBUFFER, 0);

        BITMAPINFO bmi {};
        bmi.bmiHeader.biSize        = sizeof (BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth       = compFboW;
        bmi.bmiHeader.biHeight      = compFboH; // positive = bottom-up DIB, matching glReadPixels
        bmi.bmiHeader.biPlanes      = 1;
        bmi.bmiHeader.biBitCount    = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        HDC hdc = GetDCEx (gdiTargetHwnd, nullptr, DCX_CACHE);
        if (hdc == nullptr)
            return false;

        const int lines = SetDIBitsToDevice (hdc,
                                             dstX, dstY,
                                             (DWORD) compFboW, (DWORD) compFboH,
                                             0, 0,
                                             0, (UINT) compFboH,
                                             cpuReadScratch.data(),
                                             &bmi,
                                             DIB_RGB_COLORS);
        ReleaseDC (gdiTargetHwnd, hdc);
        return lines > 0;
    }

    bool presentFrame (UINT syncInterval)
    {
        if (glCompFbo == 0 || d3dContext == nullptr || curW <= 0 || curH <= 0)
            return false;

        if (curSwapChainFree)
        {
            if (dcompSurface == nullptr || dcompDevice == nullptr)
                return false;

            const bool interopBlitted = blitGlCompToInteropTexture();
            const size_t rowBytes = (size_t) curW * 4u;
            if (! interopBlitted)
                readAndFlipGlCompToCpu (rowBytes);

            Microsoft::WRL::ComPtr<ID3D11Texture2D> surfTex;
            POINT updateOffset {};
            const HRESULT hrBegin = dcompSurface->BeginDraw (nullptr,
                                                             __uuidof (ID3D11Texture2D),
                                                             reinterpret_cast<void**> (surfTex.GetAddressOf()),
                                                             &updateOffset);
            if (FAILED (hrBegin) || surfTex == nullptr)
            {
                if (hrBegin == DXGI_ERROR_DEVICE_REMOVED || hrBegin == DXGI_ERROR_DEVICE_RESET)
                    releaseOnGlThread();
                return false;
            }

            if (interopBlitted)
            {
                const D3D11_BOX srcBox { 0u, 0u, 0u, (UINT) curW, (UINT) curH, 1u };
                d3dContext->CopySubresourceRegion (surfTex.Get(), 0u,
                                                   (UINT) updateOffset.x, (UINT) updateOffset.y, 0u,
                                                   sharedTexture.Get(), 0u, &srcBox);
            }
            else
            {
                const D3D11_BOX dstBox {
                    (UINT) updateOffset.x,
                    (UINT) updateOffset.y,
                    0u,
                    (UINT) updateOffset.x + (UINT) curW,
                    (UINT) updateOffset.y + (UINT) curH,
                    1u
                };
                d3dContext->UpdateSubresource (surfTex.Get(), 0u, &dstBox,
                                               cpuFlipScratch.data(), (UINT) rowBytes, 0u);
            }

            const HRESULT hrEnd = dcompSurface->EndDraw();
            if (FAILED (hrEnd))
            {
                releaseOnGlThread();
                return false;
            }

            if (! visualAttached && dcompTarget != nullptr && dcompVisual != nullptr)
            {
                dcompVisual->SetContent (dcompSurface.Get());
                dcompTarget->SetRoot (dcompVisual.Get());
            }

            const HRESULT hrCommit = dcompDevice->Commit();
            d3dContext->Flush();
            if (FAILED (hrCommit))
            {
                releaseOnGlThread();
                return false;
            }

            visualAttached = true;
            if (syncInterval > 0u)
                dcompDevice->WaitForCommitCompletion();
            return true;
        }

        if (swapChain == nullptr)
            return false;

        Microsoft::WRL::ComPtr<ID3D11Texture2D> backBuf;
        if (FAILED (swapChain->GetBuffer (0, __uuidof (ID3D11Texture2D),
                                          reinterpret_cast<void**> (backBuf.GetAddressOf())))
            || backBuf == nullptr)
        {
            releaseOnGlThread();
            return false;
        }

        bool copied = false;
        if (blitGlCompToInteropTexture())
        {
            d3dContext->CopyResource (backBuf.Get(), sharedTexture.Get());
            copied = true;
        }

        if (! copied)
        {
            const size_t rowBytes = (size_t) curW * 4u;
            readAndFlipGlCompToCpu (rowBytes);
            d3dContext->UpdateSubresource (backBuf.Get(), 0, nullptr, cpuFlipScratch.data(), (UINT) rowBytes, 0);
        }

        const HRESULT hr = swapChain->Present (syncInterval, 0);
        if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)
        {
            releaseOnGlThread();
            return false;
        }
        return SUCCEEDED (hr);
    }

    void detachVisual() noexcept
    {
        if (visualAttached && dcompTarget != nullptr && dcompDevice != nullptr)
        {
            dcompTarget->SetRoot (nullptr);
            dcompDevice->Commit();
        }
        visualAttached = false;
    }

    void releaseOnGlThread() noexcept
    {
        detachVisual();
        releaseInteropTexture();
        releaseGlCompFbo();

        dcompVisual.Reset();
        dcompTarget.Reset();
        dcompSurface.Reset();
        dcompDevice.Reset();
        swapChain.Reset();

        if (hInteropDev != nullptr && fnWglDXCloseDeviceNV != nullptr)
            fnWglDXCloseDeviceNV (hInteropDev);
        hInteropDev = nullptr;

        d3dContext.Reset();
        d3dDevice.Reset();
        boundHwnd = nullptr;
        curW = 0;
        curH = 0;
        dcompDeviceBoundToDxgi = false;
        curSwapChainFree = false;
        curAlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
        cpuReadScratch.clear();
        cpuReadScratch.shrink_to_fit();
        cpuFlipScratch.clear();
        cpuFlipScratch.shrink_to_fit();
    }

private:
    using FnD3D11CreateDevice         = HRESULT (WINAPI*) (IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT,
                                                           const D3D_FEATURE_LEVEL*, UINT, UINT,
                                                           ID3D11Device**, D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);
    using FnCreateDXGIFactory1        = HRESULT (WINAPI*) (REFIID, void**);
    using FnDCompositionCreateDevice  = HRESULT (WINAPI*) (IDXGIDevice*, REFIID, void**);

    using FnWglDXOpenDeviceNV         = HANDLE (WINAPI*) (void*);
    using FnWglDXCloseDeviceNV        = BOOL   (WINAPI*) (HANDLE);
    using FnWglDXRegisterObjectNV     = HANDLE (WINAPI*) (HANDLE, void*, GLuint, GLenum, GLenum);
    using FnWglDXUnregisterObjectNV   = BOOL   (WINAPI*) (HANDLE, HANDLE);
    using FnWglDXLockObjectsNV        = BOOL   (WINAPI*) (HANDLE, GLint, HANDLE*);
    using FnWglDXUnlockObjectsNV      = BOOL   (WINAPI*) (HANDLE, GLint, HANDLE*);

    struct SysDllFns
    {
        FnD3D11CreateDevice        d3d11CreateDevice        = nullptr;
        FnCreateDXGIFactory1       createDxgiFactory1       = nullptr;
        FnDCompositionCreateDevice dcompCreateDevice        = nullptr;
    };

    static const SysDllFns& getSysFns() noexcept
    {
        static const SysDllFns fns = []() -> SysDllFns
        {
            SysDllFns out;
            if (HMODULE mD3d = LoadLibraryW (L"d3d11.dll"))
                out.d3d11CreateDevice = reinterpret_cast<FnD3D11CreateDevice> (GetProcAddress (mD3d, "D3D11CreateDevice"));
            if (HMODULE mDxgi = LoadLibraryW (L"dxgi.dll"))
                out.createDxgiFactory1 = reinterpret_cast<FnCreateDXGIFactory1> (GetProcAddress (mDxgi, "CreateDXGIFactory1"));
            if (HMODULE mDcomp = LoadLibraryW (L"dcomp.dll"))
                out.dcompCreateDevice = reinterpret_cast<FnDCompositionCreateDevice> (GetProcAddress (mDcomp, "DCompositionCreateDevice"));
            return out;
        }();
        return fns;
    }

    void resolveWglInteropFns() noexcept
    {
        if (wglInteropResolved)
            return;
        wglInteropResolved = true;
        fnWglDXOpenDeviceNV       = reinterpret_cast<FnWglDXOpenDeviceNV>       (OpenGLHelpers::getExtensionFunction ("wglDXOpenDeviceNV"));
        fnWglDXCloseDeviceNV      = reinterpret_cast<FnWglDXCloseDeviceNV>      (OpenGLHelpers::getExtensionFunction ("wglDXCloseDeviceNV"));
        fnWglDXRegisterObjectNV   = reinterpret_cast<FnWglDXRegisterObjectNV>   (OpenGLHelpers::getExtensionFunction ("wglDXRegisterObjectNV"));
        fnWglDXUnregisterObjectNV = reinterpret_cast<FnWglDXUnregisterObjectNV> (OpenGLHelpers::getExtensionFunction ("wglDXUnregisterObjectNV"));
        fnWglDXLockObjectsNV      = reinterpret_cast<FnWglDXLockObjectsNV>      (OpenGLHelpers::getExtensionFunction ("wglDXLockObjectsNV"));
        fnWglDXUnlockObjectsNV    = reinterpret_cast<FnWglDXUnlockObjectsNV>    (OpenGLHelpers::getExtensionFunction ("wglDXUnlockObjectsNV"));
    }

    void releaseInteropTexture() noexcept
    {
        if (hInteropDev != nullptr && hInteropObj != nullptr && fnWglDXUnregisterObjectNV != nullptr)
            fnWglDXUnregisterObjectNV (hInteropDev, hInteropObj);
        hInteropObj = nullptr;
        interopRboAttached = false;

        if (glInteropFbo != 0)
        {
            glDeleteFramebuffers (1, &glInteropFbo);
            glInteropFbo = 0;
        }
        if (glInteropRbo != 0)
        {
            glDeleteRenderbuffers (1, &glInteropRbo);
            glInteropRbo = 0;
        }
        sharedTexture.Reset();
    }

    void releaseGlCompFbo() noexcept
    {
        if (glCompFbo != 0)
        {
            glDeleteFramebuffers (1, &glCompFbo);
            glCompFbo = 0;
        }
        if (glCompColorTex != 0)
        {
            glDeleteTextures (1, &glCompColorTex);
            glCompColorTex = 0;
        }
        if (glCompDepthStencilRbo != 0)
        {
            glDeleteRenderbuffers (1, &glCompDepthStencilRbo);
            glCompDepthStencilRbo = 0;
        }
        compFboW = 0;
        compFboH = 0;
        compHasDepthStencil = false;
    }

    bool ensureGlCompFbo (int width, int height, bool needDepthStencil)
    {
        if (glCompFbo != 0 && compFboW == width && compFboH == height && compHasDepthStencil == needDepthStencil)
            return true;

        releaseGlCompFbo();

        glGenFramebuffers (1, &glCompFbo);
        glGenTextures (1, &glCompColorTex);
        if (glCompFbo == 0 || glCompColorTex == 0)
        {
            releaseGlCompFbo();
            return false;
        }

        glBindTexture (GL_TEXTURE_2D, glCompColorTex);
        glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glBindTexture (GL_TEXTURE_2D, 0);

        glBindFramebuffer (GL_FRAMEBUFFER, glCompFbo);
        glFramebufferTexture2D (GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, glCompColorTex, 0);

        if (needDepthStencil)
        {
            glGenRenderbuffers (1, &glCompDepthStencilRbo);
            if (glCompDepthStencilRbo != 0)
            {
                glBindRenderbuffer (GL_RENDERBUFFER, glCompDepthStencilRbo);
                glRenderbufferStorage (GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, width, height);
                glBindRenderbuffer (GL_RENDERBUFFER, 0);
                glFramebufferRenderbuffer (GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, glCompDepthStencilRbo);
            }
        }

        const GLenum status = glCheckFramebufferStatus (GL_FRAMEBUFFER);
        glBindFramebuffer (GL_FRAMEBUFFER, 0);
        if (status != GL_FRAMEBUFFER_COMPLETE)
        {
            releaseGlCompFbo();
            return false;
        }

        compFboW = width;
        compFboH = height;
        compHasDepthStencil = needDepthStencil;
        return true;
    }

    bool allocateInteropTexture (int width, int height)
    {
        releaseInteropTexture();
        if (hInteropDev == nullptr || d3dDevice == nullptr || fnWglDXRegisterObjectNV == nullptr)
            return false;

        D3D11_TEXTURE2D_DESC td {};
        td.Width            = (UINT) width;
        td.Height           = (UINT) height;
        td.MipLevels        = 1;
        td.ArraySize        = 1;
        td.Format           = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage            = D3D11_USAGE_DEFAULT;
        td.BindFlags        = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

        if (FAILED (d3dDevice->CreateTexture2D (&td, nullptr, sharedTexture.GetAddressOf())) || sharedTexture == nullptr)
            return false;

        glGenRenderbuffers (1, &glInteropRbo);
        glGenFramebuffers (1, &glInteropFbo);
        if (glInteropRbo == 0 || glInteropFbo == 0)
        {
            releaseInteropTexture();
            return false;
        }

        constexpr GLenum kWglAccessReadWriteNv = 0x0001;
        interopRboAttached = false;
        hInteropObj = fnWglDXRegisterObjectNV (hInteropDev, sharedTexture.Get(), glInteropRbo, GL_RENDERBUFFER, kWglAccessReadWriteNv);
        if (hInteropObj == nullptr)
        {
            releaseInteropTexture();
            return false;
        }

        return true;
    }

    bool blitGlCompToInteropTexture() noexcept
    {
        if (hInteropDev == nullptr || hInteropObj == nullptr || glInteropFbo == 0 || sharedTexture == nullptr
            || fnWglDXLockObjectsNV == nullptr || fnWglDXUnlockObjectsNV == nullptr)
            return false;

        if (! fnWglDXLockObjectsNV (hInteropDev, 1, &hInteropObj))
            return false;

        glBindFramebuffer (GL_READ_FRAMEBUFFER, glCompFbo);
        glBindFramebuffer (GL_DRAW_FRAMEBUFFER, glInteropFbo);
        // [Y2Kmeter patch] Y2K.AttachInteropRboOnce: attach glInteropRbo once on first lock per allocation
        if (! interopRboAttached)
        {
            glFramebufferRenderbuffer (GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, glInteropRbo);
            interopRboAttached = true;
        }
        glDisable (GL_SCISSOR_TEST);
       #ifdef GL_FRAMEBUFFER_SRGB
        glDisable (GL_FRAMEBUFFER_SRGB);
       #endif
        // GPU Y-flip: OpenGL bottom-up [0..curH] -> D3D11 top-down [curH..0]
        glBlitFramebuffer (0, 0, curW, curH,
                           0, curH, curW, 0,
                           GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer (GL_READ_FRAMEBUFFER, 0);
        glBindFramebuffer (GL_DRAW_FRAMEBUFFER, 0);
        fnWglDXUnlockObjectsNV (hInteropDev, 1, &hInteropObj);
        return true;
    }

    void readAndFlipGlCompToCpu (size_t rowBytes)
    {
        const size_t totalBytes = rowBytes * (size_t) curH;
        cpuReadScratch.resize (totalBytes);
        cpuFlipScratch.resize (totalBytes);

        glBindBuffer (GL_PIXEL_PACK_BUFFER, 0);
        glBindFramebuffer (GL_READ_FRAMEBUFFER, glCompFbo);
        glPixelStorei (GL_PACK_ALIGNMENT, 1);
        constexpr GLenum kGlBgra = 0x80E1; // GL_BGRA
        glReadPixels (0, 0, curW, curH, kGlBgra, GL_UNSIGNED_BYTE, cpuReadScratch.data());
        glBindFramebuffer (GL_READ_FRAMEBUFFER, 0);

        for (int y = 0; y < curH; ++y)
            std::memcpy (cpuFlipScratch.data() + (size_t) y * rowBytes,
                         cpuReadScratch.data() + (size_t) (curH - 1 - y) * rowBytes,
                         rowBytes);
    }

    bool ensureD3DAndDComp (HWND targetHwnd, int width, int height,
                            bool swapChainFree, bool wantPremulAlpha)
    {
        const auto& sys = getSysFns();
        if (sys.d3d11CreateDevice == nullptr || sys.createDxgiFactory1 == nullptr || sys.dcompCreateDevice == nullptr)
            return false;

        resolveWglInteropFns();

        if (boundHwnd != nullptr && boundHwnd != targetHwnd)
            releaseOnGlThread();

        Microsoft::WRL::ComPtr<IDXGIFactory2> dxgiFactory;
        if (FAILED (sys.createDxgiFactory1 (__uuidof (IDXGIFactory2),
                                            reinterpret_cast<void**> (dxgiFactory.GetAddressOf())))
            || dxgiFactory == nullptr)
            return false;

        if (d3dDevice == nullptr)
        {
            const D3D_FEATURE_LEVEL featureLevels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };

            // First try matching the exact DXGI adapter owning the current OpenGL context (handles Optimus dual-GPU laptops)
            if (fnWglDXOpenDeviceNV != nullptr)
            {
                for (UINT idx = 0;; ++idx)
                {
                    Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
                    if (dxgiFactory->EnumAdapters1 (idx, adapter.GetAddressOf()) == DXGI_ERROR_NOT_FOUND)
                        break;

                    Microsoft::WRL::ComPtr<ID3D11Device> candDev;
                    Microsoft::WRL::ComPtr<ID3D11DeviceContext> candCtx;
                    if (SUCCEEDED (sys.d3d11CreateDevice (adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                                                          D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                                          featureLevels, (UINT) numElementsInArray (featureLevels),
                                                          D3D11_SDK_VERSION,
                                                          candDev.GetAddressOf(), nullptr, candCtx.GetAddressOf())))
                    {
                        if (HANDLE hDev = fnWglDXOpenDeviceNV (candDev.Get()))
                        {
                            d3dDevice   = candDev;
                            d3dContext  = candCtx;
                            hInteropDev = hDev;
                            break;
                        }
                    }
                }
            }

            // Fallback if WGL_NV_DX_interop is absent (e.g. VM / WARP)
            if (d3dDevice == nullptr)
            {
                if (FAILED (sys.d3d11CreateDevice (nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                                   D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                                   featureLevels, (UINT) numElementsInArray (featureLevels),
                                                   D3D11_SDK_VERSION,
                                                   d3dDevice.GetAddressOf(), nullptr, d3dContext.GetAddressOf())))
                {
                    if (FAILED (sys.d3d11CreateDevice (nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
                                                       D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                                       featureLevels, (UINT) numElementsInArray (featureLevels),
                                                       D3D11_SDK_VERSION,
                                                       d3dDevice.GetAddressOf(), nullptr, d3dContext.GetAddressOf())))
                        return false;
                }
            }
        }

        if (swapChainFree)
        {
            if (dcompDevice != nullptr && ! dcompDeviceBoundToDxgi)
            {
                detachVisual();
                dcompVisual.Reset();
                dcompTarget.Reset();
                dcompSurface.Reset();
                swapChain.Reset();
                dcompDevice.Reset();
            }

            if (dcompDevice == nullptr)
            {
                // IDCompositionDevice::CreateSurface requires a non-null IDXGIDevice*
                Microsoft::WRL::ComPtr<IDXGIDevice> dxgiDevice;
                if (FAILED (d3dDevice.As (&dxgiDevice)) || dxgiDevice == nullptr)
                    return false;

                if (FAILED (sys.dcompCreateDevice (dxgiDevice.Get(), __uuidof (IDCompositionDevice),
                                                   reinterpret_cast<void**> (dcompDevice.GetAddressOf())))
                    || dcompDevice == nullptr)
                    return false;
                dcompDeviceBoundToDxgi = true;
            }

            if (swapChain != nullptr)
            {
                detachVisual();
                swapChain.Reset();
                visualAttached = false;
            }

            const DXGI_ALPHA_MODE desiredAlpha = wantPremulAlpha
                ? DXGI_ALPHA_MODE_PREMULTIPLIED
                : DXGI_ALPHA_MODE_IGNORE;

            if (dcompSurface == nullptr || ! curSwapChainFree
                || curW != width || curH != height || curAlphaMode != desiredAlpha)
            {
                dcompSurface.Reset();
                if (FAILED (dcompDevice->CreateSurface ((UINT) width, (UINT) height,
                                                        DXGI_FORMAT_B8G8R8A8_UNORM,
                                                        desiredAlpha,
                                                        dcompSurface.GetAddressOf()))
                    || dcompSurface == nullptr)
                    return false;

                if (sharedTexture == nullptr || curW != width || curH != height)
                    allocateInteropTexture (width, height);

                curW = width;
                curH = height;
                curAlphaMode = desiredAlpha;
                curSwapChainFree = true;
                visualAttached = false;
            }
        }
        else
        {
            if (dcompSurface != nullptr || curSwapChainFree)
            {
                detachVisual();
                dcompSurface.Reset();
                curSwapChainFree = false;
                visualAttached = false;
            }

            if (dcompDevice == nullptr)
            {
                // Pass nullptr so DirectComposition handles cross-adapter Optimus presentation natively
                if (FAILED (sys.dcompCreateDevice (nullptr, __uuidof (IDCompositionDevice),
                                                   reinterpret_cast<void**> (dcompDevice.GetAddressOf())))
                    || dcompDevice == nullptr)
                    return false;
                dcompDeviceBoundToDxgi = false;
            }

            if (swapChain == nullptr)
            {
                DXGI_SWAP_CHAIN_DESC1 scd {};
                scd.Width            = (UINT) width;
                scd.Height           = (UINT) height;
                scd.Format           = DXGI_FORMAT_B8G8R8A8_UNORM;
                scd.SampleDesc.Count = 1;
                scd.BufferUsage      = DXGI_USAGE_RENDER_TARGET_OUTPUT;
                scd.BufferCount      = 2;
                scd.Scaling          = DXGI_SCALING_STRETCH;
                scd.SwapEffect       = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
                scd.AlphaMode        = DXGI_ALPHA_MODE_PREMULTIPLIED;

                if (FAILED (dxgiFactory->CreateSwapChainForComposition (d3dDevice.Get(), &scd, nullptr, swapChain.GetAddressOf()))
                    || swapChain == nullptr)
                    return false;

                curW = width;
                curH = height;
                curAlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
                allocateInteropTexture (width, height);
            }
            else if (curW != width || curH != height)
            {
                releaseInteropTexture();
                if (d3dContext != nullptr)
                {
                    d3dContext->ClearState();
                    d3dContext->Flush();
                }
                const HRESULT hr = swapChain->ResizeBuffers (2, (UINT) width, (UINT) height, DXGI_FORMAT_B8G8R8A8_UNORM, 0);
                if (FAILED (hr))
                {
                    releaseOnGlThread();
                    return false;
                }
                curW = width;
                curH = height;
                allocateInteropTexture (width, height);
            }
        }

        if (dcompTarget == nullptr)
        {
            if (FAILED (dcompDevice->CreateTargetForHwnd (targetHwnd, TRUE, dcompTarget.GetAddressOf()))
                || dcompTarget == nullptr)
                return false;
            boundHwnd = targetHwnd;
        }

        if (dcompVisual == nullptr)
        {
            if (FAILED (dcompDevice->CreateVisual (dcompVisual.GetAddressOf()))
                || dcompVisual == nullptr)
                return false;
            visualAttached = false;
        }

        return true;
    }

    Microsoft::WRL::ComPtr<ID3D11Device>        d3dDevice;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> d3dContext;
    Microsoft::WRL::ComPtr<IDXGISwapChain1>     swapChain;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>     sharedTexture;
    Microsoft::WRL::ComPtr<IDCompositionDevice>  dcompDevice;
    Microsoft::WRL::ComPtr<IDCompositionTarget>  dcompTarget;
    Microsoft::WRL::ComPtr<IDCompositionVisual>  dcompVisual;
    Microsoft::WRL::ComPtr<IDCompositionSurface> dcompSurface;

    HWND   boundHwnd      = nullptr;
    HANDLE hInteropDev    = nullptr;
    HANDLE hInteropObj    = nullptr;
    GLuint glInteropRbo   = 0;
    GLuint glInteropFbo   = 0;
    bool   interopRboAttached = false;

    GLuint glCompFbo             = 0;
    GLuint glCompColorTex        = 0;
    GLuint glCompDepthStencilRbo = 0;
    int    compFboW              = 0;
    int    compFboH              = 0;
    bool   compHasDepthStencil   = false;

    int    curW                   = 0;
    int    curH                   = 0;
    bool   visualAttached         = false;
    bool   dcompDeviceBoundToDxgi = false;
    bool   curSwapChainFree       = false;
    DXGI_ALPHA_MODE curAlphaMode  = DXGI_ALPHA_MODE_UNSPECIFIED;

    bool                      wglInteropResolved        = false;
    FnWglDXOpenDeviceNV       fnWglDXOpenDeviceNV       = nullptr;
    FnWglDXCloseDeviceNV      fnWglDXCloseDeviceNV      = nullptr;
    FnWglDXRegisterObjectNV   fnWglDXRegisterObjectNV   = nullptr;
    FnWglDXUnregisterObjectNV fnWglDXUnregisterObjectNV = nullptr;
    FnWglDXLockObjectsNV      fnWglDXLockObjectsNV      = nullptr;
    FnWglDXUnlockObjectsNV    fnWglDXUnlockObjectsNV    = nullptr;

    std::vector<uint8> cpuReadScratch;
    std::vector<uint8> cpuFlipScratch;
};

//==============================================================================
class OpenGLContext::NativeContext  : private ComponentPeer::ScaleFactorListener,
                                      private AsyncUpdater
{
public:
    NativeContext (Component& component,
                   const OpenGLPixelFormat& pixelFormat,
                   void* contextToShareWithIn,
                   bool /*useMultisampling*/,
                   OpenGLVersion version)
        : sharedContext (contextToShareWithIn),
          needDepthStencilBuffer (pixelFormat.depthBufferBits > 0 || pixelFormat.stencilBufferBits > 0)
    {
        placeholderComponent.reset (new PlaceholderComponent (*this));
        createNativeWindow (component);

        PIXELFORMATDESCRIPTOR pfd;
        initialisePixelFormatDescriptor (pfd, pixelFormat);

        auto pixFormat = ChoosePixelFormat (dc.get(), &pfd);

        if (pixFormat != 0)
            SetPixelFormat (dc.get(), pixFormat, &pfd);

        initialiseWGLExtensions (dc.get());
        renderContext.reset (createRenderContext (version, dc.get()));

        if (renderContext != nullptr)
        {
            makeActive();

            auto wglFormat = wglChoosePixelFormatExtension (pixelFormat);
            deactivateCurrentContext();

            if (wglFormat != pixFormat && wglFormat != 0)
            {
                // can't change the pixel format of a window, so need to delete the
                // old one and create a new one.
                dc.reset();
                destroyDCompWindow();
                nativeWindow = nullptr;
                createNativeWindow (component);

                if (SetPixelFormat (dc.get(), wglFormat, &pfd))
                {
                    renderContext.reset();
                    renderContext.reset (createRenderContext (version, dc.get()));
                }
            }

            component.getTopLevelComponent()->repaint();
            component.repaint();
        }
    }

    ~NativeContext() override
    {
        cancelPendingUpdate();
        renderContext.reset();
        dc.reset();
        destroyDCompWindow();

        if (safeComponent != nullptr)
            if (auto* peer = safeComponent->getTopLevelComponent()->getPeer())
                peer->removeScaleFactorListener (this);
    }

    InitResult initialiseOnRenderThread (OpenGLContext& c)
    {
        threadAwarenessSetter = std::make_unique<ScopedThreadDPIAwarenessSetter> (nativeWindow->getNativeHandle());
        context = &c;

        if (sharedContext != nullptr)
        {
            if (! wglShareLists ((HGLRC) sharedContext, renderContext.get()))
            {
                TCHAR messageBuffer[256] = {};

                FormatMessage (FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                               nullptr,
                               GetLastError(),
                               MAKELANGID (LANG_NEUTRAL, SUBLANG_DEFAULT),
                               messageBuffer,
                               (DWORD) numElementsInArray (messageBuffer) - 1,
                               nullptr);

                DBG (messageBuffer);
                jassertfalse;
            }
        }

        return InitResult::success;
    }

    void shutdownOnRenderThread()
    {
        if (makeActive())
            dcompPresenter.releaseOnGlThread();
        activeFrameBufferId.store (0, std::memory_order_relaxed);
        usingDCompNow.store (false, std::memory_order_release);
        usingGdiFallbackNow.store (false, std::memory_order_release);
        deactivateCurrentContext();
        context = nullptr;
        threadAwarenessSetter = nullptr;
    }

    static void deactivateCurrentContext()  { wglMakeCurrent (nullptr, nullptr); }
    bool makeActive() const noexcept        { return isActive() || wglMakeCurrent (dc.get(), renderContext.get()) != FALSE; }
    bool isActive() const noexcept          { return wglGetCurrentContext() == renderContext.get(); }

    void prepareFrameTarget (int width, int height, bool wantTransparentComp, bool wantSwapChainFree = false) noexcept
    {
        wantTransparentCompNow.store (wantTransparentComp, std::memory_order_release);
        wantSwapChainFreeNow.store (wantSwapChainFree, std::memory_order_release);

        if ((wantTransparentComp || wantSwapChainFree) && dcompHwnd != nullptr && width > 0 && height > 0)
        {
            const GLuint fbo = dcompPresenter.beginFrame (dcompHwnd, width, height, needDepthStencilBuffer,
                                                          wantSwapChainFree, wantTransparentComp);
            if (fbo != 0)
            {
                usingGdiFallbackNow.store (false, std::memory_order_release);
                activeFrameBufferId.store (fbo, std::memory_order_relaxed);
                glBindFramebuffer (GL_FRAMEBUFFER, fbo);
                glViewport (0, 0, width, height);
                glDisable (GL_SCISSOR_TEST);
                glColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
                glClearColor (0.0f, 0.0f, 0.0f, wantTransparentComp ? 0.0f : 1.0f);
                glClear (GL_COLOR_BUFFER_BIT | (needDepthStencilBuffer ? (GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT) : 0));
                return;
            }
        }

        if (wantSwapChainFree && width > 0 && height > 0)
        {
            // Never fall back to WGL FBO 0 / SwapBuffers when swapChainFree mode is requested
            const GLuint fbo = dcompPresenter.ensureFallbackGlCompFbo (width, height, needDepthStencilBuffer);
            if (fbo != 0)
            {
                usingGdiFallbackNow.store (true, std::memory_order_release);
                activeFrameBufferId.store (fbo, std::memory_order_relaxed);
                glBindFramebuffer (GL_FRAMEBUFFER, fbo);
                glViewport (0, 0, width, height);
                glDisable (GL_SCISSOR_TEST);
                glColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
                glClearColor (0.0f, 0.0f, 0.0f, wantTransparentComp ? 0.0f : 1.0f);
                glClear (GL_COLOR_BUFFER_BIT | (needDepthStencilBuffer ? (GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT) : 0));
                return;
            }
        }

        usingGdiFallbackNow.store (false, std::memory_order_release);
        if (usingDCompNow.load (std::memory_order_acquire))
            dcompPresenter.detachVisual();

        activeFrameBufferId.store (0, std::memory_order_relaxed);
        glBindFramebuffer (GL_FRAMEBUFFER, 0);
    }

    void swapBuffers (bool isPacedNonContinuous = false) noexcept
    {
        const bool forceNoSwapChain = wantSwapChainFreeNow.load (std::memory_order_acquire);

        if (activeFrameBufferId.load (std::memory_order_relaxed) != 0)
        {
            if (! usingGdiFallbackNow.load (std::memory_order_acquire))
            {
                const UINT syncInterval = isPacedNonContinuous ? 0u : (UINT) jlimit (0, 1, cachedSwapInterval);
                if (dcompPresenter.presentFrame (syncInterval))
                {
                    const bool firstSwap = ! std::exchange (haveBuffersBeenSwapped, true);
                    const bool switchedToDComp = ! usingDCompNow.exchange (true, std::memory_order_acq_rel);
                    const bool wantTrans = wantTransparentCompNow.load (std::memory_order_acquire);
                    const bool transChanged = (lastAsyncTransparentState.exchange (wantTrans, std::memory_order_acq_rel) != wantTrans);
                    if (firstSwap || switchedToDComp || transChanged)
                        triggerAsyncUpdate();
                    return;
                }
            }

            if (forceNoSwapChain)
            {
                usingGdiFallbackNow.store (true, std::memory_order_release);
                const HWND gdiHwnd = gdiFallbackHwnd.load (std::memory_order_acquire);
                if (gdiHwnd != nullptr)
                    dcompPresenter.presentGdiFallback (gdiHwnd, 0, 0);
                else if (parentTopHwnd != nullptr)
                    dcompPresenter.presentGdiFallback (parentTopHwnd,
                                                       lastBoundsX.load (std::memory_order_relaxed),
                                                       lastBoundsY.load (std::memory_order_relaxed));

                const bool firstSwap = ! std::exchange (haveBuffersBeenSwapped, true);
                const bool switchedFromDComp = usingDCompNow.exchange (false, std::memory_order_acq_rel);
                if (firstSwap || switchedFromDComp || gdiHwnd == nullptr)
                    triggerAsyncUpdate();
                return;
            }

            // Fallback to WGL if non-swapChainFree DComp present failed due to device loss
            activeFrameBufferId.store (0, std::memory_order_relaxed);
        }

        if (forceNoSwapChain)
            return;

        SwapBuffers (dc.get());

        const bool firstSwap = ! std::exchange (haveBuffersBeenSwapped, true);
        const bool switchedToWgl = usingDCompNow.exchange (false, std::memory_order_acq_rel);
        if (firstSwap || switchedToWgl)
            triggerAsyncUpdate();
    }

    bool setSwapInterval (int numFramesPerSwap)
    {
        jassert (isActive()); // this can only be called when the context is active
        cachedSwapInterval = numFramesPerSwap;
        return wglSwapIntervalEXT != nullptr && wglSwapIntervalEXT (numFramesPerSwap) != FALSE;
    }

    int getSwapInterval() const
    {
        jassert (isActive()); // this can only be called when the context is active
        return wglGetSwapIntervalEXT != nullptr ? wglGetSwapIntervalEXT() : cachedSwapInterval;
    }

    void updateWindowPosition (Rectangle<int> bounds)
    {
        if (nativeWindow != nullptr)
        {
            if (! approximatelyEqual (nativeScaleFactor, 1.0))
                bounds = (bounds.toDouble() * nativeScaleFactor).toNearestInt();

            lastBoundsX.store (bounds.getX(), std::memory_order_relaxed);
            lastBoundsY.store (bounds.getY(), std::memory_order_relaxed);
            lastBoundsW.store (jmax (1, bounds.getWidth()), std::memory_order_relaxed);
            lastBoundsH.store (jmax (1, bounds.getHeight()), std::memory_order_relaxed);

            SetWindowPos ((HWND) nativeWindow->getNativeHandle(), nullptr,
                          bounds.getX(), bounds.getY(), bounds.getWidth(), bounds.getHeight(),
                          SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER);

            if (dcompHwnd != nullptr)
                SetWindowPos (dcompHwnd, HWND_TOP,
                              bounds.getX(), bounds.getY(), bounds.getWidth(), bounds.getHeight(),
                              SWP_NOACTIVATE | SWP_NOOWNERZORDER);

            if (const HWND gdiHwnd = gdiFallbackHwnd.load (std::memory_order_acquire))
                SetWindowPos (gdiHwnd, HWND_TOP,
                              bounds.getX(), bounds.getY(), bounds.getWidth(), bounds.getHeight(),
                              SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        }
    }

    bool createdOk() const noexcept                 { return getRawContext() != nullptr; }
    void* getRawContext() const noexcept            { return renderContext.get(); }
    unsigned int getFrameBufferID() const noexcept  { return activeFrameBufferId.load (std::memory_order_relaxed); }

    void triggerRepaint()
    {
        if (context != nullptr)
            context->triggerRepaint();
    }

    struct Locker
    {
        explicit Locker (NativeContext& ctx) : lock (ctx.mutex) {}
        const ScopedLock lock;
    };

    HWND getNativeHandle()
    {
        if (nativeWindow != nullptr)
            return (HWND) nativeWindow->getNativeHandle();

        return nullptr;
    }

    void addListener (NativeContextListener&) {}
    void removeListener (NativeContextListener&) {}

private:
    //==============================================================================
    void handleAsyncUpdate() override
    {
        const bool useDComp  = usingDCompNow.load (std::memory_order_acquire);
        const bool useGdi    = usingGdiFallbackNow.load (std::memory_order_acquire);
        const bool wantTrans = wantTransparentCompNow.load (std::memory_order_acquire);

        if (useDComp && dcompHwnd != nullptr)
        {
            if (! IsWindowVisible (dcompHwnd))
                ShowWindow (dcompHwnd, SW_SHOWNA);
            if (nativeWindow != nullptr)
                nativeWindow->setVisible (false);
            if (const HWND gdiHwnd = gdiFallbackHwnd.load (std::memory_order_acquire))
                if (IsWindowVisible (gdiHwnd))
                    ShowWindow (gdiHwnd, SW_HIDE);

            if (wantTrans)
            {
                if (parentTopHwnd != nullptr && IsWindow (parentTopHwnd))
                {
                    RECT rc {};
                    if (GetClientRect (parentTopHwnd, &rc) && rc.right > rc.left && rc.bottom > rc.top)
                    {
                        if (HDC topDc = GetDCEx (parentTopHwnd, nullptr, DCX_CACHE))
                        {
                            PatBlt (topDc, 0, 0, rc.right - rc.left, rc.bottom - rc.top, BLACKNESS);
                            ReleaseDC (parentTopHwnd, topDc);
                            patBltClearedTopHwnd = true;
                        }
                    }
                }
            }
            else if (patBltClearedTopHwnd)
            {
                patBltClearedTopHwnd = false;
                if (parentTopHwnd != nullptr && IsWindow (parentTopHwnd))
                    RedrawWindow (parentTopHwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
            }
        }
        else if (useGdi)
        {
            HWND gdiHwnd = gdiFallbackHwnd.load (std::memory_order_acquire);
            if (gdiHwnd == nullptr && parentTopHwnd != nullptr && IsWindow (parentTopHwnd) && getDCompChildWindowClass() != 0)
            {
                gdiHwnd = CreateWindowExW (WS_EX_TRANSPARENT,
                                           L"Y2K_JuceGlDCompChild",
                                           L"",
                                           WS_CHILD,
                                           lastBoundsX.load (std::memory_order_relaxed),
                                           lastBoundsY.load (std::memory_order_relaxed),
                                           lastBoundsW.load (std::memory_order_relaxed),
                                           lastBoundsH.load (std::memory_order_relaxed),
                                           parentTopHwnd,
                                           nullptr,
                                           GetModuleHandleW (nullptr),
                                           nullptr);
                gdiFallbackHwnd.store (gdiHwnd, std::memory_order_release);
            }
            if (gdiHwnd != nullptr && ! IsWindowVisible (gdiHwnd))
                ShowWindow (gdiHwnd, SW_SHOWNA);
            if (nativeWindow != nullptr)
                nativeWindow->setVisible (false);
            if (dcompHwnd != nullptr && IsWindowVisible (dcompHwnd))
                ShowWindow (dcompHwnd, SW_HIDE);
        }
        else
        {
            if (nativeWindow != nullptr && haveBuffersBeenSwapped)
                nativeWindow->setVisible (true);
            if (dcompHwnd != nullptr && IsWindowVisible (dcompHwnd))
                ShowWindow (dcompHwnd, SW_HIDE);
            if (const HWND gdiHwnd = gdiFallbackHwnd.load (std::memory_order_acquire))
                if (IsWindowVisible (gdiHwnd))
                    ShowWindow (gdiHwnd, SW_HIDE);
        }
    }

    static void initialiseWGLExtensions (HDC dcIn)
    {
        static bool initialised = false;

        if (initialised)
            return;

        initialised = true;

        const auto dummyContext = wglCreateContext (dcIn);
        wglMakeCurrent (dcIn, dummyContext);

        #define JUCE_INIT_WGL_FUNCTION(name)    name = (type_ ## name) OpenGLHelpers::getExtensionFunction (#name);
        JUCE_INIT_WGL_FUNCTION (wglChoosePixelFormatARB)
        JUCE_INIT_WGL_FUNCTION (wglSwapIntervalEXT)
        JUCE_INIT_WGL_FUNCTION (wglGetSwapIntervalEXT)
        JUCE_INIT_WGL_FUNCTION (wglCreateContextAttribsARB)
        #undef JUCE_INIT_WGL_FUNCTION

        wglMakeCurrent (nullptr, nullptr);
        wglDeleteContext (dummyContext);
    }

    static void initialisePixelFormatDescriptor (PIXELFORMATDESCRIPTOR& pfd, const OpenGLPixelFormat& pixelFormat)
    {
        zerostruct (pfd);
        pfd.nSize           = sizeof (pfd);
        pfd.nVersion        = 1;
       #ifndef PFD_SUPPORT_COMPOSITION
        constexpr DWORD kPfdSupportComposition = 0x00008000;
       #else
        constexpr DWORD kPfdSupportComposition = PFD_SUPPORT_COMPOSITION;
       #endif
        pfd.dwFlags         = PFD_SUPPORT_OPENGL | PFD_DRAW_TO_WINDOW | PFD_DOUBLEBUFFER | kPfdSupportComposition;
        pfd.iPixelType      = PFD_TYPE_RGBA;
        pfd.iLayerType      = PFD_MAIN_PLANE;
        pfd.cColorBits      = (BYTE) (pixelFormat.redBits + pixelFormat.greenBits + pixelFormat.blueBits);
        pfd.cRedBits        = (BYTE) pixelFormat.redBits;
        pfd.cGreenBits      = (BYTE) pixelFormat.greenBits;
        pfd.cBlueBits       = (BYTE) pixelFormat.blueBits;
        pfd.cAlphaBits      = (BYTE) pixelFormat.alphaBits;
        pfd.cDepthBits      = (BYTE) pixelFormat.depthBufferBits;
        pfd.cStencilBits    = (BYTE) pixelFormat.stencilBufferBits;
        pfd.cAccumBits      = (BYTE) (pixelFormat.accumulationBufferRedBits + pixelFormat.accumulationBufferGreenBits
                                        + pixelFormat.accumulationBufferBlueBits + pixelFormat.accumulationBufferAlphaBits);
        pfd.cAccumRedBits   = (BYTE) pixelFormat.accumulationBufferRedBits;
        pfd.cAccumGreenBits = (BYTE) pixelFormat.accumulationBufferGreenBits;
        pfd.cAccumBlueBits  = (BYTE) pixelFormat.accumulationBufferBlueBits;
        pfd.cAccumAlphaBits = (BYTE) pixelFormat.accumulationBufferAlphaBits;
    }

    static HGLRC createRenderContext (OpenGLVersion version, HDC dcIn)
    {
        const auto components = [&]() -> Optional<Version>
        {
            switch (version)
            {
                case OpenGLVersion::openGL3_2: return Version { 3, 2 };
                case OpenGLVersion::openGL4_1: return Version { 4, 1 };
                case OpenGLVersion::openGL4_3: return Version { 4, 3 };

                case OpenGLVersion::defaultGLVersion: break;
            }

            return {};
        }();

        if (components.hasValue() && wglCreateContextAttribsARB != nullptr)
        {
           #if JUCE_DEBUG
            constexpr auto contextFlags = WGL_CONTEXT_DEBUG_BIT_ARB;
            constexpr auto noErrorChecking = GL_FALSE;
           #else
            constexpr auto contextFlags = 0;
            constexpr auto noErrorChecking = GL_TRUE;
           #endif

            const int attribs[] =
            {
                WGL_CONTEXT_MAJOR_VERSION_ARB,   components->major,
                WGL_CONTEXT_MINOR_VERSION_ARB,   components->minor,
                WGL_CONTEXT_PROFILE_MASK_ARB,    WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
                WGL_CONTEXT_FLAGS_ARB,           contextFlags,
                WGL_CONTEXT_OPENGL_NO_ERROR_ARB, noErrorChecking,
                0
            };

            const auto c = wglCreateContextAttribsARB (dcIn, nullptr, attribs);

            if (c != nullptr)
                return c;
        }

        return wglCreateContext (dcIn);
    }

    //==============================================================================
    struct PlaceholderComponent  : public Component
    {
        explicit PlaceholderComponent (NativeContext& c)
            : context (c)
        {
            setOpaque (true);
        }

        // The windowing code will call this when a paint callback happens
        void handleCommandMessage (int) override   { context.triggerRepaint(); }

        NativeContext& context;
    };

    //==============================================================================
    void nativeScaleFactorChanged (double newScaleFactor) override
    {
        if (approximatelyEqual (newScaleFactor, nativeScaleFactor)
            || safeComponent == nullptr)
            return;

        if (auto* peer = safeComponent->getTopLevelComponent()->getPeer())
        {
            nativeScaleFactor = newScaleFactor;
            updateWindowPosition (peer->getAreaCoveredBy (*safeComponent));
        }
    }

    static ATOM getDCompChildWindowClass() noexcept
    {
        static const ATOM atom = []() -> ATOM
        {
            WNDCLASSEXW wc {};
            wc.cbSize        = sizeof (wc);
            wc.lpfnWndProc   = [] (HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT
            {
                if (m == WM_ERASEBKGND) return 1;
                if (m == WM_NCHITTEST)  return HTTRANSPARENT;
                return DefWindowProcW (h, m, w, l);
            };
            wc.hInstance     = GetModuleHandleW (nullptr);
            wc.lpszClassName = L"Y2K_JuceGlDCompChild";
            return RegisterClassExW (&wc);
        }();
        return atom;
    }

    void destroyDCompWindow() noexcept
    {
        if (const HWND gdiHwnd = gdiFallbackHwnd.exchange (nullptr, std::memory_order_acq_rel))
        {
            if (IsWindow (gdiHwnd))
                DestroyWindow (gdiHwnd);
        }
        if (dcompHwnd != nullptr)
        {
            if (IsWindow (dcompHwnd))
                DestroyWindow (dcompHwnd);
            dcompHwnd = nullptr;
        }
        parentTopHwnd = nullptr;
    }

    void createNativeWindow (Component& component)
    {
        auto* topComp = component.getTopLevelComponent();

        {
            auto* parentHWND = topComp->getWindowHandle();
            parentTopHwnd = static_cast<HWND> (parentHWND);

            ScopedThreadDPIAwarenessSetter setter { parentHWND };
            nativeWindow.reset (createNonRepaintingEmbeddedWindowsPeer (*placeholderComponent, topComp));

            if (parentTopHwnd != nullptr && getDCompChildWindowClass() != 0)
            {
               #ifndef WS_EX_NOREDIRECTIONBITMAP
                constexpr DWORD kExNoRedirectionBitmap = 0x00200000L;
               #else
                constexpr DWORD kExNoRedirectionBitmap = WS_EX_NOREDIRECTIONBITMAP;
               #endif
                dcompHwnd = CreateWindowExW (kExNoRedirectionBitmap | WS_EX_TRANSPARENT,
                                             L"Y2K_JuceGlDCompChild",
                                             L"",
                                             WS_CHILD,
                                             0, 0, 1, 1,
                                             parentTopHwnd,
                                             nullptr,
                                             GetModuleHandleW (nullptr),
                                             nullptr);
            }
        }

        if (auto* peer = topComp->getPeer())
        {
            safeComponent = Component::SafePointer<Component> (&component);

            nativeScaleFactor = peer->getPlatformScaleFactor();
            updateWindowPosition (peer->getAreaCoveredBy (component));
            peer->addScaleFactorListener (this);
        }

        dc = std::unique_ptr<std::remove_pointer_t<HDC>, DeviceContextDeleter> { GetDC ((HWND) nativeWindow->getNativeHandle()),
                                                                                 DeviceContextDeleter { (HWND) nativeWindow->getNativeHandle() } };
    }

    int wglChoosePixelFormatExtension (const OpenGLPixelFormat& pixelFormat) const
    {
        int format = 0;

        if (wglChoosePixelFormatARB != nullptr)
        {
            int atts[64];
            int n = 0;

            atts[n++] = WGL_DRAW_TO_WINDOW_ARB;   atts[n++] = GL_TRUE;
            atts[n++] = WGL_SUPPORT_OPENGL_ARB;   atts[n++] = GL_TRUE;
            atts[n++] = WGL_DOUBLE_BUFFER_ARB;    atts[n++] = GL_TRUE;
            atts[n++] = WGL_PIXEL_TYPE_ARB;       atts[n++] = WGL_TYPE_RGBA_ARB;
            atts[n++] = WGL_ACCELERATION_ARB;
            atts[n++] = WGL_FULL_ACCELERATION_ARB;

            atts[n++] = WGL_COLOR_BITS_ARB;  atts[n++] = pixelFormat.redBits + pixelFormat.greenBits + pixelFormat.blueBits;
            atts[n++] = WGL_RED_BITS_ARB;    atts[n++] = pixelFormat.redBits;
            atts[n++] = WGL_GREEN_BITS_ARB;  atts[n++] = pixelFormat.greenBits;
            atts[n++] = WGL_BLUE_BITS_ARB;   atts[n++] = pixelFormat.blueBits;
            atts[n++] = WGL_ALPHA_BITS_ARB;  atts[n++] = pixelFormat.alphaBits;
            atts[n++] = WGL_DEPTH_BITS_ARB;  atts[n++] = pixelFormat.depthBufferBits;

            atts[n++] = WGL_STENCIL_BITS_ARB;       atts[n++] = pixelFormat.stencilBufferBits;
            atts[n++] = WGL_ACCUM_RED_BITS_ARB;     atts[n++] = pixelFormat.accumulationBufferRedBits;
            atts[n++] = WGL_ACCUM_GREEN_BITS_ARB;   atts[n++] = pixelFormat.accumulationBufferGreenBits;
            atts[n++] = WGL_ACCUM_BLUE_BITS_ARB;    atts[n++] = pixelFormat.accumulationBufferBlueBits;
            atts[n++] = WGL_ACCUM_ALPHA_BITS_ARB;   atts[n++] = pixelFormat.accumulationBufferAlphaBits;

            if (pixelFormat.multisamplingLevel > 0
                  && OpenGLHelpers::isExtensionSupported ("GL_ARB_multisample"))
            {
                atts[n++] = WGL_SAMPLE_BUFFERS_ARB;
                atts[n++] = 1;
                atts[n++] = WGL_SAMPLES_ARB;
                atts[n++] = pixelFormat.multisamplingLevel;
            }

            atts[n++] = 0;
            jassert (n <= numElementsInArray (atts));

            int formats[128] = {};
            UINT formatsCount = 0;
            if (wglChoosePixelFormatARB (dc.get(), atts, nullptr, (UINT) numElementsInArray (formats), formats, &formatsCount)
                && formatsCount > 0)
            {
               #ifndef PFD_SUPPORT_COMPOSITION
                constexpr DWORD kPfdSupportComposition = 0x00008000;
               #else
                constexpr DWORD kPfdSupportComposition = PFD_SUPPORT_COMPOSITION;
               #endif
                format = formats[0];
                for (UINT i = 0; i < formatsCount; ++i)
                {
                    PIXELFORMATDESCRIPTOR cand {};
                    cand.nSize = sizeof (cand);
                    if (DescribePixelFormat (dc.get(), formats[i], sizeof (cand), &cand) != 0
                        && (cand.dwFlags & kPfdSupportComposition) != 0
                        && cand.cAlphaBits >= pixelFormat.alphaBits)
                    {
                        format = formats[i];
                        break;
                    }
                }
            }
        }

        return format;
    }

    //==============================================================================
    #define JUCE_DECLARE_WGL_EXTENSION_FUNCTION(name, returnType, params) \
        typedef returnType (__stdcall *type_ ## name) params; static type_ ## name name;

    JUCE_DECLARE_WGL_EXTENSION_FUNCTION (wglChoosePixelFormatARB,    BOOL,  (HDC, const int*, const FLOAT*, UINT, int*, UINT*))
    JUCE_DECLARE_WGL_EXTENSION_FUNCTION (wglSwapIntervalEXT,         BOOL,  (int))
    JUCE_DECLARE_WGL_EXTENSION_FUNCTION (wglGetSwapIntervalEXT,      int,   ())
    JUCE_DECLARE_WGL_EXTENSION_FUNCTION (wglCreateContextAttribsARB, HGLRC, (HDC, HGLRC, const int*))
    #undef JUCE_DECLARE_WGL_EXTENSION_FUNCTION

    //==============================================================================
    struct RenderContextDeleter
    {
        void operator() (HGLRC ptr) const { wglDeleteContext (ptr); }
    };

    struct DeviceContextDeleter
    {
        void operator() (HDC ptr) const { ReleaseDC (hwnd, ptr); }
        HWND hwnd;
    };

    CriticalSection mutex;
    std::unique_ptr<PlaceholderComponent> placeholderComponent;
    std::unique_ptr<ComponentPeer> nativeWindow;
    std::unique_ptr<ScopedThreadDPIAwarenessSetter> threadAwarenessSetter;
    Component::SafePointer<Component> safeComponent;
    std::unique_ptr<std::remove_pointer_t<HGLRC>, RenderContextDeleter> renderContext;
    std::unique_ptr<std::remove_pointer_t<HDC>, DeviceContextDeleter> dc;
    OpenGLContext* context = nullptr;
    void* sharedContext = nullptr;
    double nativeScaleFactor = 1.0;
    bool haveBuffersBeenSwapped = false;
    bool needDepthStencilBuffer = false;
    int cachedSwapInterval = 1;
    HWND parentTopHwnd = nullptr;
    HWND dcompHwnd = nullptr;
    std::atomic<HWND> gdiFallbackHwnd { nullptr };
    std::atomic<int> lastBoundsX { 0 };
    std::atomic<int> lastBoundsY { 0 };
    std::atomic<int> lastBoundsW { 1 };
    std::atomic<int> lastBoundsH { 1 };
    std::atomic<unsigned int> activeFrameBufferId { 0 };
    std::atomic<bool> usingDCompNow { false };
    std::atomic<bool> usingGdiFallbackNow { false };
    std::atomic<bool> wantTransparentCompNow { false };
    std::atomic<bool> wantSwapChainFreeNow { false };
    std::atomic<bool> lastAsyncTransparentState { false };
    bool patBltClearedTopHwnd = false;
    WinDCompGlPresenter dcompPresenter;

    //==============================================================================
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NativeContext)
};


//==============================================================================
bool OpenGLHelpers::isContextActive()
{
    return wglGetCurrentContext() != nullptr;
}

} // namespace juce
