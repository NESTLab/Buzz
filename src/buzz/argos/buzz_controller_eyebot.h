#ifndef BUZZ_CONTROLLER_EYEBOT_H
#define BUZZ_CONTROLLER_EYEBOT_H

/**
 * @file buzz_controller_eyebot.h
 * @brief ARGoS controller that runs a Buzz script on an eye-bot.
 */

#include <buzz/argos/buzz_controller.h>
#include <argos3/plugins/robots/generic/control_interface/ci_quadrotor_position_actuator.h>
#include <argos3/plugins/robots/generic/control_interface/ci_leds_actuator.h>
#include <argos3/plugins/robots/generic/control_interface/ci_colored_blob_perspective_camera_sensor.h>

using namespace argos;

/**
 * Buzz controller for the eye-bot.
 * It adds the sensors and actuators of the eye-bot to CBuzzController.
 */
class CBuzzControllerEyeBot : public CBuzzController {

public:

   CBuzzControllerEyeBot();
   virtual ~CBuzzControllerEyeBot();

   /**
    * Initializes the controller.
    * Gets the eye-bot devices that the robot has: position actuator, LEDs and camera.
    * Then calls CBuzzController::Init().
    * Throws a CARGoSException on error.
    * @param t_node The XML node of the controller.
    */
   virtual void Init(TConfigurationNode& t_node);

   /**
    * Stores the sensor readings in global variables.
    * Calls CBuzzController::UpdateSensors(), then, if the robot has a
    * camera, sets @c blobs: a table of blobs with px, py and color.
    */
   virtual void UpdateSensors();

   /**
    * Flies up to an altitude of 2 m, keeping the same x and y.
    * Needs the positioning sensor.
    * @return false if the robot is already at 2 m (within 1 cm), true otherwise.
    */
   bool TakeOff();

   /**
    * Lands: flies down to an altitude of 0, keeping the same x and y.
    * Needs the positioning sensor.
    * @return false if the robot is already on the ground (within 1 cm), true otherwise.
    */
   bool Land();

   /**
    * Moves the robot by a vector, relative to its current position.
    * A vector longer than 1 m is shortened to 1 m.
    * @param c_heading The vector, in meters.
    */
   void SetDirection(const CVector3& c_heading);

   /**
    * Rotates the robot around the vertical axis.
    * @param c_yaw The angle to add to the current yaw.
    */
   void SetYaw(const CRadians& c_yaw);

   /**
    * Sets the color of all the LEDs.
    * @param c_color The color.
    */
   void SetLEDs(const CColor& c_color);

   /**
    * Sets the color of one LED.
    * @param un_idx The index of the LED.
    * @param c_color The color.
    */
   void SetLED(UInt32 un_idx, const CColor& c_color);

   /**
    * Enables the camera.
    */
   void CameraEnable();

   /**
    * Disables the camera.
    */
   void CameraDisable();

protected:

   /**
    * Registers the global functions of the eye-bot in the VM.
    * Calls CBuzzController::RegisterFunctions(), then adds the functions of
    * the devices that the robot has: takeoff() and land() (they also need
    * the positioning sensor), goto(), gotoc(), gotop(), rotate(), set_leds(), set_led(), camera_enable()
    * and camera_disable().
    * @return The VM state.
    */
   virtual buzzvm_state RegisterFunctions();

protected:

   /** Pointer to the position actuator */
   CCI_QuadRotorPositionActuator* m_pcPropellers;
   /** Pointer to the LEDs actuator */
   CCI_LEDsActuator* m_pcLEDs;
   /** Pointer to the camera sensor */
   CCI_ColoredBlobPerspectiveCameraSensor* m_pcCamera;

};

#endif
