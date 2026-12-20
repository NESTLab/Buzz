#ifndef BUZZ_CONTROLLER_FOOTBOT_H
#define BUZZ_CONTROLLER_FOOTBOT_H

/**
 * @file buzz_controller_footbot.h
 * @brief ARGoS controller that runs a Buzz script on a foot-bot.
 */

#include <buzz/argos/buzz_controller.h>
#include <argos3/plugins/robots/generic/control_interface/ci_differential_steering_actuator.h>
#include <argos3/plugins/robots/generic/control_interface/ci_differential_steering_sensor.h>
#include <argos3/plugins/robots/generic/control_interface/ci_leds_actuator.h>
#include <argos3/plugins/robots/generic/control_interface/ci_colored_blob_omnidirectional_camera_sensor.h>
#include <argos3/plugins/robots/foot-bot/control_interface/ci_footbot_proximity_sensor.h>
#include <argos3/plugins/robots/foot-bot/control_interface/ci_footbot_light_sensor.h>
#include <argos3/plugins/robots/foot-bot/control_interface/ci_footbot_gripper_actuator.h>
#include <argos3/plugins/robots/foot-bot/control_interface/ci_footbot_turret_actuator.h>

using namespace argos;

/**
 * Buzz controller for the foot-bot.
 * It adds the sensors and actuators of the foot-bot to CBuzzController.
 */
class CBuzzControllerFootBot : public CBuzzController {

public:

   /**
    * The parameters to turn a heading vector into wheel speeds.
    * See SetWheelSpeedsFromVector().
    */
   struct SWheelTurningParams {
      /**
       * The turning mechanism.
       * The robot can be in three different turning states.
       */
      enum ETurningMechanism
      {
         NO_TURN = 0, ///< go straight
         SOFT_TURN,   ///< both wheels are turning forwards, but at different speeds
         HARD_TURN    ///< wheels are turning with opposite speeds
      } TurningMechanism; ///< The current turning state
      /**
       * Above this heading angle, the robot turns on the spot.
       */
      CRadians HardTurnOnAngleThreshold;
      /**
       * Below this heading angle, a robot that turns on the spot changes to a soft turn.
       */
      CRadians SoftTurnOnAngleThreshold;
      /**
       * Below this heading angle, the robot goes straight.
       */
      CRadians NoTurnAngleThreshold;
      /** Maximum wheel speed */
      Real MaxSpeed;

      /**
       * Sets the default values: 90, 70 and 10 degrees for the hard turn,
       * soft turn and no turn thresholds, and 10 for the maximum speed.
       */
      SWheelTurningParams();

      /**
       * Reads the parameters from an XML node.
       * The attributes are hard_turn_angle_threshold,
       * soft_turn_angle_threshold and no_turn_angle_threshold (in degrees),
       * and max_speed. Throws a CARGoSException if one is missing.
       * @param t_tree The XML node.
       */
      void Init(TConfigurationNode& t_tree);
   };

public:

   CBuzzControllerFootBot();
   virtual ~CBuzzControllerFootBot();

   /**
    * Initializes the controller.
    * Gets the foot-bot devices that the robot has: wheels (with the
    * parameters in the @c wheel_turning node), LEDs, gripper, turret,
    * proximity sensor, light sensor, camera and wheel sensor. Then calls
    * CBuzzController::Init().
    * Throws a CARGoSException on error.
    * @param t_node The XML node of the controller.
    */
   virtual void Init(TConfigurationNode& t_node);

   /**
    * Stores the sensor readings in global variables.
    * Calls CBuzzController::UpdateSensors(), then sets the variables of the
    * sensors that the robot has: @c proximity and @c light (tables of
    * readings with value and angle), @c blobs (camera blobs with distance,
    * angle and color) and @c wheels (velocity, covered_distance and
    * axis_length).
    */
   virtual void UpdateSensors();

   /**
    * Sets the speed of the wheels.
    * @param f_left_speed The speed of the left wheel, in cm/s.
    * @param f_right_speed The speed of the right wheel, in cm/s.
    */
   void SetWheels(Real f_left_speed, Real f_right_speed);

   /**
    * Sets the wheel speeds to move along a vector.
    * Depending on the angle of the vector, the robot goes straight, turns
    * softly or turns on the spot (see SWheelTurningParams). The length of
    * the vector is the speed, up to SWheelTurningParams::MaxSpeed.
    * @param c_heading The vector, in the frame of the robot.
    */
   void SetWheelSpeedsFromVector(const CVector2& c_heading);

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
    * Enables the omnidirectional camera.
    */
   void CameraEnable();

   /**
    * Disables the omnidirectional camera.
    */
   void CameraDisable();

   /**
    * Locks the gripper.
    */
   void GripperLock();

   /**
    * Unlocks the gripper.
    */
   void GripperUnlock();

   /**
    * Puts the turret in position control mode.
    */
   void TurretEnable();

   /**
    * Turns the turret off.
    */
   void TurretDisable();

   /**
    * Sets the rotation of the turret.
    * @param f_rotation The angle, in radians.
    */
   void TurretSet(Real f_rotation);

protected:

   /**
    * Registers the global functions of the foot-bot in the VM.
    * Calls CBuzzController::RegisterFunctions(), then adds the functions of
    * the devices that the robot has: set_wheels(), goto(), gotoc(),
    * gotop(), set_leds(), set_led(), camera_enable(), camera_disable(),
    * gripper_lock(), gripper_unlock(), turret_enable(), turret_disable() and
    * turret_set().
    * @return The VM state.
    */
   virtual buzzvm_state RegisterFunctions();

protected:

   /** Pointer to the differential steering actuator */
   CCI_DifferentialSteeringActuator* m_pcWheelsA;
   /** Pointer to the LEDs actuator */
   CCI_LEDsActuator* m_pcLEDs;
   /** Pointer to the foot-bot gripper actuator */
   CCI_FootBotGripperActuator* m_pcGripper;
   /** Pointer to the foot-bot turret actuator */
   CCI_FootBotTurretActuator* m_pcTurretA;
   /** Pointer to the proximity sensor */
   CCI_FootBotProximitySensor* m_pcProximity;
   /** Pointer to the light sensor */
   CCI_FootBotLightSensor* m_pcLight;
   /** Pointer to the camera sensor */
   CCI_ColoredBlobOmnidirectionalCameraSensor* m_pcCamera;
   /** Pointer to the differential steering sensor */
   CCI_DifferentialSteeringSensor* m_pcWheelsS;

   /** The turning parameters. */
   SWheelTurningParams m_sWheelTurningParams;

};

#endif
