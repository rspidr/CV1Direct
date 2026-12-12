// Driver direct mode (setting driver_direct, off by default): the driver shows SteamVR's frames on the
// headset itself instead of the compositor doing it. Needs the Rift as a Windows monitor
// (steamvr.vrsettings direct_mode.enable false). The point is rolling_warp: each sent row gets the head
// pose for the moment that row lights, so the rows below the thin line above 90 Hz (which belong to the
// next frame) line up with the rows above it while the head turns.
#pragma once
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <atomic>
#include <thread>
#include <vector>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include "openvr_driver.h"

class DirectPresenter : public vr::IVRDriverDirectModeComponent
{
public:
	// distortion(eye, u, v) = the display component's ComputeDistortion. head(seconds_ahead) = head orientation
	// (w, x, y, z) in SteamVR's world for that moment. fov = tangents per eye (left, right, up, down).
	DirectPresenter( int width, int height, std::function< vr::DistortionCoordinates_t( vr::EVREye, float, float ) > distortion,
		std::function< void( double, float * ) > head, const float fov[ 2 ][ 4 ], bool rolling, double photon_s, double line_s, double period_s );
	~DirectPresenter();

	void CreateSwapTextureSet( uint32_t unPid, const SwapTextureSetDesc_t *pDesc, SwapTextureSet_t *pOut ) override;
	void DestroySwapTextureSet( vr::SharedTextureHandle_t h ) override;
	void DestroyAllSwapTextureSets( uint32_t unPid ) override;
	void GetNextSwapTextureSetIndex( vr::SharedTextureHandle_t h[ 2 ], uint32_t ( *pIndices )[ 2 ] ) override;
	void SubmitLayer( const SubmitLayerPerEye_t ( &perEye )[ 2 ] ) override;
	void Present( vr::SharedTextureHandle_t syncTexture ) override;
	void PostPresent( const Throttling_t *pThrottling ) override;

private:
	struct Set { uint32_t pid; ID3D11Texture2D *tex[ 3 ]; ID3D11ShaderResourceView *srv[ 3 ]; HANDLE handle[ 3 ]; uint32_t index; };
	bool Init();
public:
	float auto_hdr_ = 0;   // 0-1, set from the auto_hdr setting
	float sharpen_ = 0;    // 0-1, set from the sharpen setting
	float row_shift_rows_ = 0, frame_lines_ = 0;   // panel row order, for aiming each row when it lights
	double late_draw_s_ = 0;   // late_draw_ms: draw this long before the vblank (0 = as soon as the frame arrives)
	float edge_soft_ = 0, edge_soft_deg_ = 30;   // edge_soft: soften toward the lens edge, starting this many degrees out
	float edge_mask_grid_ = 0, edge_mask_deg_ = 35;   // edge_mask: checker grid size (0 = off) and start angle
	float edge_far_tan_ = 0;   // edge_mask 2: beyond this only 1 pixel in 4 is drawn (0 = off)
	bool no_warp_ = false;   // timewarp 0: show frames exactly as rendered (test)
	float top_lock_ = 0;   // top_lock: rows above this fraction of the height use its head pose (0 = off)
	bool half_ = false;    // half_rate: the game renders every second vblank, each frame is shown twice, re-aimed
private:
	ID3D11ShaderResourceView *Srv( vr::SharedTextureHandle_t h );
	// Draws the layers (two per layer, left then right) with the eye views in srv, aimed at the next vblank.
	void Draw( const std::vector< SubmitLayerPerEye_t > &layers, const std::vector< ID3D11ShaderResourceView * > &srv );
	void VsyncLoop();
	void PresentFrame();
	unsigned present_attempts_ = 0;

	double period_s_;
	int width_, height_;
	std::function< vr::DistortionCoordinates_t( vr::EVREye, float, float ) > distortion_;
	std::function< void( double, float * ) > head_;
	float fov_[ 2 ][ 4 ];
	bool rolling_;
	double photon_s_, line_s_;

	bool tried_ = false, ok_ = false;
	ID3D11Device *dev_ = nullptr;
	ID3D11DeviceContext *ctx_ = nullptr;
	IDXGIOutput *output_ = nullptr;
	IDXGISwapChain1 *swap_ = nullptr;
	ID3D11RenderTargetView *rtv_ = nullptr;
	ID3D11VertexShader *vs_ = nullptr;
	ID3D11PixelShader *ps_ = nullptr;
	ID3D11Buffer *cb_ = nullptr;
	ID3D11SamplerState *samp_ = nullptr;
	ID3D11BlendState *blend_ = nullptr;
	ID3D11ShaderResourceView *lut_[ 3 ] = {};   // per colour: (u, v) in the eye texture for each sent pixel
	HWND hwnd_ = nullptr;
	std::thread window_thread_;

	std::mutex lock_;
	std::vector< Set > sets_;
	std::vector< SubmitLayerPerEye_t > layers_;   // two per submitted layer, left then right
	LARGE_INTEGER qpf_{};

	// half_rate: our own copies of the last frame's eye views, shown on every vblank by vsync_thread_.
	struct Held { ID3D11Texture2D *tex = nullptr; ID3D11ShaderResourceView *srv = nullptr; D3D11_TEXTURE2D_DESC desc{}; };
	std::vector< Held > held_;
	std::vector< SubmitLayerPerEye_t > held_layers_;
	std::thread vsync_thread_;
	std::atomic< bool > running_{ false };
};
