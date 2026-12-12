#include <cmath>
#include <chrono>
#include <algorithm>
#include "touch_controller.h"
#include "world_offset.h"

// What each hand should be buzzing right now; written by Haptic(), played by UpdateThread().
static std::atomic< float > g_buzz_amplitude[ 2 ];
static std::atomic< bool > g_buzz_low[ 2 ];
static std::atomic< float > g_buzz_boost{ 1.f };

#include "driverlog.h"
#include "hmd_device_driver.h"

using namespace ovrmin;

TouchController::TouchController( OvrMin *ovr, int hand )
	: ovr_( ovr ), hand_( hand ), serial_( hand == 0 ? "CV1-TOUCH-L" : "CV1-TOUCH-R" )
{
	// Written by timing/offset, measured against SteamVR's stock oculus driver. Missing = no offset.
	const std::string path = Cv1ResourcePath( "controller_offset.txt" );
	bool found = false;
	if ( FILE *f = fopen( path.c_str(), "r" ) )
	{
		int h; double v[ 7 ];
		while ( fscanf( f, "%d %lf %lf %lf %lf %lf %lf %lf", &h, &v[ 0 ], &v[ 1 ], &v[ 2 ], &v[ 3 ], &v[ 4 ], &v[ 5 ], &v[ 6 ] ) == 8 )
			if ( h == hand ) { for ( int i = 0; i < 7; i++ ) offset_[ i ] = v[ i ]; found = true; }
		fclose( f );
	}
	DriverLog( "%s controller offset %s", hand == 0 ? "left" : "right", found ? "loaded" : "not measured, using raw hand pose" );
}

TouchController::~TouchController()
{
	Deactivate();
}

vr::EVRInitError TouchController::Activate( uint32_t unObjectId )
{
	device_index_ = unObjectId;
	const bool left = hand_ == 0;

	vr::PropertyContainerHandle_t c = vr::VRProperties()->TrackedDeviceToPropertyContainer( unObjectId );
	vr::VRProperties()->SetStringProperty( c, vr::Prop_ControllerType_String, "oculus_touch" );
	// Our own copy of SteamVR's Touch profile: the stock oculus driver is disabled while we run.
	vr::VRProperties()->SetStringProperty( c, vr::Prop_InputProfilePath_String, "{cv1-bindings}/input/touch_profile.json" );
	vr::VRProperties()->SetInt32Property( c, vr::Prop_ControllerRoleHint_Int32, left ? vr::TrackedControllerRole_LeftHand : vr::TrackedControllerRole_RightHand );
	vr::VRProperties()->SetStringProperty( c, vr::Prop_ModelNumber_String, left ? "Oculus Rift CV1 (Left Controller)" : "Oculus Rift CV1 (Right Controller)" );
	vr::VRProperties()->SetStringProperty( c, vr::Prop_RenderModelName_String, left ? "oculus_cv1_controller_left" : "oculus_cv1_controller_right" );
	vr::VRProperties()->SetStringProperty( c, vr::Prop_ManufacturerName_String, "Oculus" );
	vr::VRProperties()->SetStringProperty( c, vr::Prop_TrackingSystemName_String, "oculus" );
	SetCv1Icons( c, left ? "cv1_left_controller" : "cv1_right_controller", false );

	ReadSettings();
	DriverLog( "%s controller: trigger full at %.2f, grip full at %.2f", left ? "left" : "right", trigger_full_at_.load(), grip_full_at_.load() );

	vr::IVRDriverInput *in = vr::VRDriverInput();
	in->CreateScalarComponent( c, "/input/trigger/value", &trigger_value_, vr::VRScalarType_Absolute, vr::VRScalarUnits_NormalizedOneSided );
	in->CreateBooleanComponent( c, "/input/trigger/touch", &trigger_touch_ );
	in->CreateScalarComponent( c, "/input/grip/value", &grip_value_, vr::VRScalarType_Absolute, vr::VRScalarUnits_NormalizedOneSided );
	in->CreateBooleanComponent( c, "/input/grip/touch", &grip_touch_ );
	in->CreateScalarComponent( c, "/input/joystick/x", &stick_x_, vr::VRScalarType_Absolute, vr::VRScalarUnits_NormalizedTwoSided );
	in->CreateScalarComponent( c, "/input/joystick/y", &stick_y_, vr::VRScalarType_Absolute, vr::VRScalarUnits_NormalizedTwoSided );
	in->CreateBooleanComponent( c, "/input/joystick/click", &stick_click_ );
	in->CreateBooleanComponent( c, "/input/joystick/touch", &stick_touch_ );
	in->CreateBooleanComponent( c, "/input/thumbrest/touch", &thumbrest_touch_ );
	// Left hand has X/Y and the menu button; right hand has A/B.
	in->CreateBooleanComponent( c, left ? "/input/x/click" : "/input/a/click", &lower_click_ );
	in->CreateBooleanComponent( c, left ? "/input/x/touch" : "/input/a/touch", &lower_touch_ );
	in->CreateBooleanComponent( c, left ? "/input/y/click" : "/input/b/click", &upper_click_ );
	in->CreateBooleanComponent( c, left ? "/input/y/touch" : "/input/b/touch", &upper_touch_ );
	if ( left ) in->CreateBooleanComponent( c, "/input/system/click", &system_click_ );
	in->CreateHapticComponent( c, "/output/haptic", &haptic_ );
	in->CreateSkeletonComponent( c, left ? "/input/skeleton/left" : "/input/skeleton/right", left ? "/skeleton/hand/left" : "/skeleton/hand/right",
		"/pose/raw", vr::VRSkeletalTracking_Estimated, nullptr, 0, &skeleton_ );
	UpdateSkeleton( 0.f, 0.f, 0.f ); // SteamVR wants a first pose at once: open hand

	is_active_ = true;
	thread_ = std::thread( &TouchController::UpdateThread, this );
	return vr::VRInitError_None;
}

void TouchController::Deactivate()
{
	if ( is_active_.exchange( false ) ) { thread_.join(); ovr_->Vibrate( hand_, 0.f, 0.f ); }
	device_index_ = vr::k_unTrackedDeviceIndexInvalid;
}

vr::DriverPose_t TouchController::GetPose()
{
	vr::DriverPose_t pose = { 0 };
	pose.qWorldFromDriverRotation.w = 1.f;
	world::Apply( pose );
	pose.qDriverFromHeadRotation.w = 1.f;
	pose.qRotation.w = 1.f;

	// Same look-ahead as the headset (see world::g_predict_s); SteamVR extrapolates only what is left.
	const double ahead = world::g_predict_s;
	const TrackingState state = ovr_->Tracking( ahead );
	pose.poseTimeOffset = ahead;
	const PoseStatef &hand = state.HandPoses[ hand_ ];
	const unsigned int flags = state.HandStatusFlags[ hand_ ];
	const bool tracked = ( flags & Status_OrientationTracked ) != 0;

	// A sleeping or absent controller reports no flags: show it as disconnected, not at the origin.
	pose.deviceIsConnected = flags != 0;
	pose.poseIsValid = tracked;
	pose.result = tracked ? vr::TrackingResult_Running_OK : vr::TrackingResult_Running_OutOfRange;

	// Fixed transform from the runtime's hand pose to the pose SteamVR expects for a Touch controller.
	pose.qDriverFromHeadRotation = { offset_[ 3 ], offset_[ 4 ], offset_[ 5 ], offset_[ 6 ] };
	for ( int i = 0; i < 3; i++ ) pose.vecDriverFromHeadTranslation[ i ] = offset_[ i ];

	const Quatf &q = hand.ThePose.Orientation;
	if ( tracked ) pose.qRotation = { q.w, q.x, q.y, q.z };
	double p[ 3 ] = { hand.ThePose.Position.x, hand.ThePose.Position.y, hand.ThePose.Position.z };
	double v[ 3 ] = { hand.LinearVelocity.x, hand.LinearVelocity.y, hand.LinearVelocity.z };

	// Tracking-loss rescue. While the sensors cannot see a controller the runtime keeps guessing its
	// position; measured on this setup that guess lands 1-12 cm from the truth (our own coasting and
	// head-following did far worse, 2-59 cm, and was removed). What is left to fix is the jump when the
	// sensors find it again: slide from the guess to the true position over 0.15 s instead.
	if ( rescue_ && tracked )
	{
		const double now = GetTickCount64() / 1000.0;
		if ( flags & Status_PositionTracked )
		{
			if ( lost_ )
			{
				lost_ = false;
				double gap = 0;
				for ( int i = 0; i < 3; i++ ) { blend_[ i ] = raw_lost_[ i ] - p[ i ]; gap += blend_[ i ] * blend_[ i ]; }
				blend_start_ = now;
				if ( rescue_logs_++ < 30 )
					DriverLog( "%s controller found again after %.2f s, smoothing out a %.1f cm jump", hand_ == 0 ? "left" : "right", now - lost_at_, std::sqrt( gap ) * 100 );
			}
			const double k = 1.0 - ( now - blend_start_ ) / 0.15;
			if ( k > 0 ) for ( int i = 0; i < 3; i++ ) p[ i ] += blend_[ i ] * k;
		}
		else
		{
			if ( !lost_ ) { lost_ = true; lost_at_ = now; }
			for ( int i = 0; i < 3; i++ ) raw_lost_[ i ] = p[ i ];
		}
	}
	// Steady hands: a speed-adaptive low-pass (One Euro filter). Almost no smoothing while the hand
	// moves, so throws and swings keep their timing; strong smoothing while it is nearly still, which
	// removes the shake when aiming. Velocities stay as the runtime reports them.
	if ( const int level = steady_; level > 0 && tracked )
	{
		static const double min_cutoff[ 4 ] = { 0, 6.0, 2.5, 1.0 }; // Hz at rest: light, medium, strong
		const double now = std::chrono::duration< double >( std::chrono::steady_clock::now().time_since_epoch() ).count();
		const double dt = now - filt_t_;
		std::lock_guard< std::mutex > hold( filt_lock_ );
		double jump = 0;
		for ( int i = 0; i < 3; i++ ) jump += ( p[ i ] - filt_p_[ i ] ) * ( p[ i ] - filt_p_[ i ] );
		if ( !filt_valid_ || dt <= 0 || dt > 0.1 || jump > 0.09 || !( flags & Status_PositionTracked ) )
		{
			// first sample, a gap, a jump of 30 cm or more, or a guessed position: start over, no smoothing
			filt_valid_ = ( flags & Status_PositionTracked ) != 0;
			for ( int i = 0; i < 3; i++ ) filt_p_[ i ] = p[ i ];
			filt_q_[ 0 ] = pose.qRotation.w; filt_q_[ 1 ] = pose.qRotation.x; filt_q_[ 2 ] = pose.qRotation.y; filt_q_[ 3 ] = pose.qRotation.z;
		}
		else
		{
			const double speed = std::sqrt( v[ 0 ] * v[ 0 ] + v[ 1 ] * v[ 1 ] + v[ 2 ] * v[ 2 ] );
			const double spin = std::sqrt( (double)hand.AngularVelocity.x * hand.AngularVelocity.x + (double)hand.AngularVelocity.y * hand.AngularVelocity.y + (double)hand.AngularVelocity.z * hand.AngularVelocity.z );
			auto alpha = [ dt ]( double cutoff ) { const double tau = 1.0 / ( 6.2831853 * cutoff ); return 1.0 / ( 1.0 + tau / dt ); };
			const double ap = alpha( min_cutoff[ level ] + 25.0 * speed ), aq = alpha( min_cutoff[ level ] + 4.0 * spin );
			for ( int i = 0; i < 3; i++ ) { filt_p_[ i ] += ap * ( p[ i ] - filt_p_[ i ] ); p[ i ] = filt_p_[ i ]; }
			const double target[ 4 ] = { pose.qRotation.w, pose.qRotation.x, pose.qRotation.y, pose.qRotation.z };
			double dot = 0;
			for ( int i = 0; i < 4; i++ ) dot += target[ i ] * filt_q_[ i ];
			const double sign = dot < 0 ? -1.0 : 1.0;
			double len = 0;
			for ( int i = 0; i < 4; i++ ) { filt_q_[ i ] += aq * ( sign * target[ i ] - filt_q_[ i ] ); len += filt_q_[ i ] * filt_q_[ i ]; }
			len = std::sqrt( len );
			for ( int i = 0; i < 4; i++ ) filt_q_[ i ] /= len;
			pose.qRotation = { filt_q_[ 0 ], filt_q_[ 1 ], filt_q_[ 2 ], filt_q_[ 3 ] };
		}
		filt_t_ = now;
	}
	for ( int i = 0; i < 3; i++ ) { pose.vecPosition[ i ] = p[ i ]; pose.vecVelocity[ i ] = v[ i ]; }
	// Grip angle: tilt about the controller's own x axis, then slide along its own -z (forward).
	if ( const double pitch = grip_pitch_, fwd = grip_forward_; pitch != 0 || fwd != 0 )
	{
		const vr::HmdQuaternion_t q = pose.qRotation;
		const double h = pitch * 3.14159265358979 / 360; // half angle, radians
		const vr::HmdQuaternion_t t = { std::cos( h ), std::sin( h ), 0, 0 };
		pose.qRotation = { q.w * t.w - q.x * t.x, q.w * t.x + q.x * t.w, q.y * t.w + q.z * t.x, q.z * t.w - q.y * t.x };
		if ( fwd != 0 )
		{
			// q rotates (0, 0, -1) to the controller's forward direction in the driver's space.
			const double d = fwd / 100;
			const vr::HmdQuaternion_t r = pose.qRotation;
			pose.vecPosition[ 0 ] += d * -2 * ( r.x * r.z + r.w * r.y );
			pose.vecPosition[ 1 ] += d * -2 * ( r.y * r.z - r.w * r.x );
			pose.vecPosition[ 2 ] += d * -( 1 - 2 * ( r.x * r.x + r.y * r.y ) );
		}
	}
	if ( hand_ == 1 ) world::Calibrate( pose );
	world::Tall( pose, false );
	// Spin of the hand. Games add it to a thrown object's speed (the wrist flick); without it throws
	// come out slow and low. Passed through unchanged, the form measured as correct for the headset.
	pose.vecAngularVelocity[ 0 ] = hand.AngularVelocity.x;
	pose.vecAngularVelocity[ 1 ] = hand.AngularVelocity.y;
	pose.vecAngularVelocity[ 2 ] = hand.AngularVelocity.z;
	return pose;
}

// Curls are 0 (straight) to 1 (fully bent).
void TouchController::UpdateSkeleton( float thumb, float index, float others )
{
	vr::VRBoneTransform_t bones[ eBone_Count ];
	hand_sim_.ComputeSkeletonTransforms( hand_ == 0 ? vr::TrackedControllerRole_LeftHand : vr::TrackedControllerRole_RightHand,
		{ thumb, index, others, others, others }, { 0.f, 0.f, 0.f, 0.f, 0.f }, bones );
	vr::VRDriverInput()->UpdateSkeletonComponent( skeleton_, vr::VRSkeletalMotionRange_WithController, bones, eBone_Count );
	vr::VRDriverInput()->UpdateSkeletonComponent( skeleton_, vr::VRSkeletalMotionRange_WithoutController, bones, eBone_Count );
}

// Called about once a second, so changes made in SteamVR's settings panel apply without a restart.
void TouchController::ReadSettings()
{
	rescue_ = world::Number( "tracking_rescue", 1 ) != 0;
	trigger_full_at_ = (float)world::Number( "trigger_full_at", 1 );
	grip_full_at_ = (float)world::Number( "grip_full_at", 1 );
	release_at_ = (float)world::Number( "release_at", 0 );
	g_buzz_boost = (float)std::max( 1.0, world::Number( "buzz_boost", 1 ) );
	steady_ = std::min( 3, std::max( 0, (int)world::Number( "steady_hands", 0 ) ) );
	grip_pitch_ = std::min( 45.0, std::max( -45.0, world::Number( "grip_pitch", 0 ) ) );
	grip_forward_ = std::min( 10.0, std::max( -10.0, world::Number( "grip_forward", 0 ) ) );
	if ( hand_ != 0 ) return;

	// One-shot switches from the settings panel; the left controller handles them and flips them back.
	if ( vr::VRSettings()->GetBool( "driver_cv1-bindings", "recenter_now" ) )
	{
		vr::VRSettings()->SetBool( "driver_cv1-bindings", "recenter_now", false );
		world::Recenter( *ovr_ );
	}
	if ( vr::VRSettings()->GetBool( "driver_cv1-bindings", "set_floor_now" ) )
	{
		vr::VRSettings()->SetBool( "driver_cv1-bindings", "set_floor_now", false );
		world::SetFloor( *ovr_ );
	}
	if ( vr::VRSettings()->GetBool( "driver_cv1-bindings", "reset_floor_centre" ) )
	{
		vr::VRSettings()->SetBool( "driver_cv1-bindings", "reset_floor_centre", false );
		world::Reset();
	}
}

void TouchController::UpdateInput()
{
	InputState s;
	if ( !ovr_->Input( s ) ) return;

	const bool left = hand_ == 0;
	const unsigned int b = s.Buttons, t = s.Touches;
	vr::IVRDriverInput *in = vr::VRDriverInput();

	// Stronger grab: a squeeze of `full_at` already counts as a full squeeze, and once full it stays
	// full until the finger relaxes to half of that, so a tired or twitching hand does not drop things.
	// full_at of 1 leaves the value as the controller gives it.
	// full_at above 1 ("Full press"): the value stays at or under 45% until the finger is past 90%, then
	// rises to 100%, so a game's grab or click (usually set at 50-70%) fires only near a full squeeze.
	auto boost = []( float value, float full_at, bool &held )
	{
		if ( full_at > 1.f ) return value < 0.9f ? value * 0.5f : 0.45f + ( value - 0.9f ) * 5.5f;
		if ( full_at >= 1.f || full_at <= 0.f ) return value;
		if ( value >= full_at ) held = true;
		else if ( value < full_at * 0.5f ) held = false;
		return held ? 1.f : value / full_at;
	};
	// Early let-go: a game reads "released" only near 20% squeeze, which in a fast throw comes after the
	// hand has already turned downward. After a firm squeeze (85%), falling below `release_at` reports
	// zero at once. Light holds never reach 85% and are left alone. release_at of 0 = off.
	const float release_at = release_at_;
	auto early = [ release_at ]( float raw, float out, int &state ) // state: 0 idle, 1 firm, 2 cut
	{
		if ( release_at <= 0.f || release_at >= 0.85f ) return out;
		if ( raw >= 0.85f ) state = 1;
		else if ( state == 1 && raw < release_at ) state = 2;
		else if ( raw < 0.1f ) state = 0;
		return state == 2 ? 0.f : out;
	};
	const float trigger = early( s.IndexTrigger[ hand_ ], boost( s.IndexTrigger[ hand_ ], trigger_full_at_, trigger_held_ ), trigger_release_ );
	const float grip = early( s.HandTrigger[ hand_ ], boost( s.HandTrigger[ hand_ ], grip_full_at_, grip_held_ ), grip_release_ );

	// Fingers, as far as a Touch controller knows them: index follows the trigger (lifted off it = pointing,
	// resting on it = slightly bent), the other three follow the grip, the thumb is down when it rests on
	// any button, the stick or the thumb rest. Uses the real squeeze, not the boosted one.
	const bool index_on = ( t & ( left ? Touch_LIndexTrigger : Touch_RIndexTrigger ) ) != 0;
	const bool thumb_on = ( t & ( left ? ( Touch_X | Touch_Y | Touch_LThumb | Touch_LThumbRest ) : ( Touch_A | Touch_B | Touch_RThumb | Touch_RThumbRest ) ) ) != 0;
	UpdateSkeleton( thumb_on ? 1.f : 0.f, std::max( s.IndexTrigger[ hand_ ], index_on ? 0.2f : 0.f ), s.HandTrigger[ hand_ ] );

	in->UpdateScalarComponent( trigger_value_, trigger, 0 );
	in->UpdateBooleanComponent( trigger_touch_, ( t & ( left ? Touch_LIndexTrigger : Touch_RIndexTrigger ) ) != 0, 0 );
	in->UpdateScalarComponent( grip_value_, grip, 0 );
	// The grip has no touch sensor; any squeeze counts as touching.
	in->UpdateBooleanComponent( grip_touch_, s.HandTrigger[ hand_ ] > 0.05f, 0 );
	in->UpdateScalarComponent( stick_x_, s.Thumbstick[ hand_ ].x, 0 );
	in->UpdateScalarComponent( stick_y_, s.Thumbstick[ hand_ ].y, 0 );
	in->UpdateBooleanComponent( stick_click_, ( b & ( left ? Button_LThumb : Button_RThumb ) ) != 0, 0 );
	in->UpdateBooleanComponent( stick_touch_, ( t & ( left ? Touch_LThumb : Touch_RThumb ) ) != 0, 0 );
	in->UpdateBooleanComponent( thumbrest_touch_, ( t & ( left ? Touch_LThumbRest : Touch_RThumbRest ) ) != 0, 0 );
	in->UpdateBooleanComponent( lower_click_, ( b & ( left ? Button_X : Button_A ) ) != 0, 0 );
	in->UpdateBooleanComponent( lower_touch_, ( t & ( left ? Touch_X : Touch_A ) ) != 0, 0 );
	in->UpdateBooleanComponent( upper_click_, ( b & ( left ? Button_Y : Button_B ) ) != 0, 0 );
	in->UpdateBooleanComponent( upper_touch_, ( t & ( left ? Touch_Y : Touch_B ) ) != 0, 0 );
	if ( left ) in->UpdateBooleanComponent( system_click_, ( b & Button_Enter ) != 0, 0 );

	// Floor and centre combo: both face buttons plus the stick click on one controller, held 1.5 s.
	const unsigned int combo = left ? ( Button_X | Button_Y | Button_LThumb ) : ( Button_A | Button_B | Button_RThumb );
	const unsigned long long now = GetTickCount64();
	if ( ( b & combo ) != combo ) combo_since_ = 0;
	else if ( !combo_since_ ) combo_since_ = now;
	else if ( combo_since_ != 1 && now - combo_since_ >= 1500 )
	{
		combo_since_ = 1; // done; wait for release
		world::Recenter( *ovr_ );
		g_buzz_amplitude[ hand_ ] = 1.f; g_buzz_low[ hand_ ] = true; buzz_until_ = now + 300;
	}
}


bool TouchController::Haptic( const vr::VREvent_HapticVibration_t &event )
{
	if ( event.componentHandle != haptic_ || !is_active_ ) return false;
	const float amplitude = event.fAmplitude < 0.f ? 0.f : event.fAmplitude > 1.f ? 1.f : event.fAmplitude;
	// Games often send zero-length pulses many times a second; anything under 50 ms cannot be felt on this motor.
	const float seconds = event.fDurationSeconds < 0.05f ? 0.05f : event.fDurationSeconds;
	g_buzz_amplitude[ hand_ ] = amplitude;
	g_buzz_low[ hand_ ] = event.fFrequency <= 200.f; // Touch has two pitches: 160 Hz and 320 Hz
	if ( !logged_buzz_.exchange( true ) )
		DriverLog( "first buzz on %s controller: amplitude %.2f, %.0f Hz, %.3f s", hand_ == 0 ? "left" : "right", event.fAmplitude, event.fFrequency, event.fDurationSeconds );
	buzz_until_ = amplitude > 0.f ? GetTickCount64() + (unsigned long long)( seconds * 1000.f ) : 0;
	return true;
}
void TouchController::UpdateThread()
{
	// High priority: a busy game cannot delay the hand pose (same as the headset's thread).
	SetThreadPriority( GetCurrentThread(), THREAD_PRIORITY_HIGHEST );
	while ( is_active_ )
	{
		// Stop a finished buzz. The exchange only clears the deadline we just saw, so a newer buzz is not cut off.
		unsigned long long until = buzz_until_;
		const unsigned long long now = GetTickCount64();
		if ( until && now >= until ) buzz_until_.compare_exchange_strong( until, 0 );
		else if ( until && now >= next_buzz_chunk_ )
		{
			// Measured by feel on this setup: the runtime's simple on/off buzz call is ignored without
			// input focus, but queued sample buffers play. Feed the queue in chunks of at most 50 ms so
			// a buzz stops soon after its deadline. Samples are amplitudes at 320 per second; every
			// second one at zero gives the 160 Hz pitch.
			unsigned char samples[ 16 ];
			const int count = (int)std::min< unsigned long long >( 16, std::max< unsigned long long >( 4, ( until - now ) * 320 / 1000 ) );
			// buzz_boost (settings panel): games often ask for 20-50% strength, which is faint on Touch.
			const unsigned char level = (unsigned char)( std::min( 1.f, g_buzz_amplitude[ hand_ ] * g_buzz_boost.load() ) * 255.f );
			for ( int i = 0; i < count; i++ ) samples[ i ] = g_buzz_low[ hand_ ] && ( i & 1 ) ? 0 : level;
			ovr_->VibrateSamples( hand_, samples, count );
			next_buzz_chunk_ = now + count * 1000 / 320;
		}

		vr::VRServerDriverHost()->TrackedDevicePoseUpdated( device_index_, GetPose(), sizeof( vr::DriverPose_t ) );
		UpdateInput();
		if ( ++settings_tick_ % 1000 == 0 ) ReadSettings();
		// 1 ms: a pose about 1000 times a second, as often as the runtime's IMU updates.
		world::SleepOneMs();
	}
}
