#ifndef BUZZ_CONTROLLER_H
#define BUZZ_CONTROLLER_H

/**
 * @file buzz_controller.h
 * @brief ARGoS controller that runs a Buzz script.
 */

#include <argos3/core/control_interface/ci_controller.h>
#include <argos3/plugins/robots/generic/control_interface/ci_differential_steering_actuator.h>
#include <argos3/plugins/robots/generic/control_interface/ci_leds_actuator.h>
#include <argos3/plugins/robots/generic/control_interface/ci_positioning_sensor.h>
#include <argos3/plugins/robots/generic/control_interface/ci_range_and_bearing_actuator.h>
#include <argos3/plugins/robots/generic/control_interface/ci_range_and_bearing_sensor.h>
#include <argos3/plugins/robots/generic/control_interface/ci_battery_sensor.h>
#include <argos3/core/utility/math/ray3.h>
#include <argos3/core/utility/datatypes/set.h>
#include <argos3/core/utility/math/rng.h>
#include <buzz/buzzvm.h>
#include <buzz/buzzdebug.h>
#include <string>
#include <list>

using namespace argos;

/**
 * ARGoS controller that runs a Buzz script.
 * It loads the bytecode and the debug information of the script, stores the
 * sensor readings in global variables, and sends and receives Buzz messages
 * through the range-and-bearing device. The controllers of specific robots
 * derive from it.
 */
class CBuzzController : public CCI_Controller {

public:

   /**
    * Debugging information that the Buzz QT user functions draw.
    */
   struct SDebug {
      /** A ray and its color */
      struct SRay {
         CRay3 Ray;    ///< The ray
         CColor Color; ///< The color of the ray
         /**
          * Creates a ray.
          * @param c_color The color.
          * @param c_start The start point.
          * @param c_end The end point.
          */
         SRay(const CColor& c_color,
              const CVector3& c_start,
              const CVector3& c_end);
      };
      /** Trajectory-related data */
      struct {
         /** Whether trajectory tracking is on or off */
         bool Tracking;
         /** Max number of trajectory points to store */
         SInt32 MaxPoints;
         /** Trajectory data */
         std::list<CVector3> Data;
         /** Drawing color */
         CColor Color;
      } Trajectory; ///< The trajectory of the robot
      /** Message */
      struct {
         /** Message text */
         std::string Text;
         /** Text color */
         CColor Color;
      } Msg; ///< Text drawn above the robot
      /** Rays to draw */
      std::vector<SRay*> Rays;
      /** Constructor */
      SDebug();
      /** Destructor */
      ~SDebug();
      /** Data clearing at each step */
      void Clear();
      /**
       * Enables trajectory tracking.
       * @param n_size The number of points to keep.
       */
      void TrajectoryEnable(SInt32 n_size);
      /**
       * Disables trajectory tracking.
       * The stored points are kept.
       */
      void TrajectoryDisable();
      /**
       * Adds a point at the front of the trajectory.
       * The oldest points are dropped so that at most Trajectory.MaxPoints
       * points are kept.
       * @param c_pos The point.
       */
      void TrajectoryAdd(const CVector3& c_pos);
      /**
       * Removes all the points of the trajectory.
       */
      void TrajectoryClear();
      /**
       * Adds a ray to draw.
       * @param c_color The color.
       * @param c_start The start point.
       * @param c_end The end point.
       */
      void RayAdd(const CColor& c_color,
                  const CVector3& c_start,
                  const CVector3& c_end);
      /**
       * Removes all the rays to draw.
       */
      void RayClear();
   };

public:

   CBuzzController();
   virtual ~CBuzzController();

   /**
    * Initializes the controller.
    * Gets the range-and-bearing actuator and sensor, and the positioning
    * and battery sensors if the robot has them. Takes the Buzz robot id from
    * the ARGoS id: the number after the last '_', or else the first number
    * in the id. If the XML node has both the @c bytecode_file and the
    * @c debug_file attributes, loads the script with SetBytecode();
    * otherwise creates a VM with no code.
    * Throws a CARGoSException on error, for example if the id has no number.
    * @param t_node The XML node of the controller.
    */
   virtual void Init(TConfigurationNode& t_node);

   /**
    * Resets the controller.
    * Calls the Buzz function reset() and clears the debugging information.
    * Then loads the script again with SetBytecode(), or only updates the
    * sensor variables if no script was loaded. If reset() fails, prints the
    * error and the stacks, and does nothing else.
    */
   virtual void Reset();

   /**
    * Executes one control step.
    * Adds the current position to the trajectory if tracking is on. If the
    * VM is ready, processes the incoming messages, updates the sensor
    * variables, calls the Buzz function step() and sends the outgoing
    * messages. If the VM is not ready or step() fails, prints an error.
    */
   virtual void ControlStep();

   /**
    * Calls the Buzz function destroy(), then destroys the VM and the debug
    * information.
    */
   virtual void Destroy();

   /**
    * Returns the name of the bytecode file.
    * @return The file name, or an empty string if no script was loaded.
    */
   inline const std::string& GetBytecodeFName() const {
      return m_strBytecodeFName;
   }

   /**
    * Returns the name of the debug information file.
    * @return The file name, or an empty string if no script was loaded.
    */
   inline const std::string& GetDbgInfoFName() const {
      return m_strDbgInfoFName;
   }

   /**
    * Loads a script.
    * Replaces the VM with a new one and reads the bytecode and the debug
    * information. Seeds math.rng with the ARGoS random number generator,
    * calls RegisterFunctions() and UpdateSensors(), executes the global part
    * of the script and calls the Buzz function init().
    * Throws a CARGoSException if a file can't be read, or if loading the
    * bytecode, registering the functions or executing the global part
    * fails. If init() fails, prints the error and the stacks.
    * @param str_bc_fname The name of the bytecode file.
    * @param str_dbg_fname The name of the debug information file.
    */
   virtual void SetBytecode(const std::string& str_bc_fname,
                            const std::string& str_dbg_fname);

   /**
    * Returns the Buzz VM.
    * @return The VM, or NULL before Init().
    */
   inline const buzzvm_t GetBuzzVM() const {
      return m_tBuzzVM;
   }

   /**
    * Returns the Buzz VM.
    * @return The VM, or NULL before Init().
    */
   inline buzzvm_t GetBuzzVM() {
      return m_tBuzzVM;
   }

   /**
    * Returns the debugging information drawn in the simulator.
    * @return The debugging information.
    */
   inline SDebug& GetARGoSDebugInfo() {
      return m_sDebug;
   }

   /**
    * Returns the debugging information drawn in the simulator.
    * @return The debugging information.
    */
   inline const SDebug& GetARGoSDebugInfo() const {
      return m_sDebug;
   }

   /**
    * Returns the Buzz debug information of the script.
    * It maps bytecode offsets to positions in the source files.
    * @return The debug information, or NULL if no script was loaded.
    */
   inline buzzdebug_t& GetBuzzDbgInfo() {
      return m_tBuzzDbgInfo;
   }

   /**
    * Returns the Buzz debug information of the script.
    * It maps bytecode offsets to positions in the source files.
    * @return The debug information, or NULL if no script was loaded.
    */
   inline const buzzdebug_t& GetBuzzDbgInfo() const {
      return m_tBuzzDbgInfo;
   }

   /**
    * Returns a description of the current VM error.
    * The description starts with the position in the source (file:line:col)
    * if the debug information has it, or with the bytecode offset otherwise.
    * @return The description, or "Script not loaded!" if there is no debug
    * information.
    */
   std::string ErrorInfo();

   /**
    * Map from the type tag of an ARGoS entity to true, for the robot types
    * that have a Buzz controller.
    */
   typedef std::map<size_t, bool> TBuzzRobots;

   /**
    * Returns the robot types registered with REGISTER_BUZZ_ROBOT().
    * The Buzz QT user functions use it to find the robots to draw.
    * @return The registered robot types.
    */
   static TBuzzRobots& BUZZ_ROBOTS() {
      static TBuzzRobots tBuzzRobots;
      return tBuzzRobots;
   }

   /**
    * Stores an object in a global variable.
    * @param str_key The name of the variable. It is registered as a protected string.
    * @param t_obj The object.
    * @return The VM state.
    */
   buzzvm_state Register(const std::string& str_key,
                         buzzobj_t t_obj);

   /**
    * Stores an integer in a global variable.
    * @param str_key The name of the variable. It is registered as a protected string.
    * @param n_value The value.
    * @return The VM state.
    */
   buzzvm_state Register(const std::string& str_key,
                         SInt32 n_value);

   /**
    * Stores a number in a global variable, as a float.
    * @param str_key The name of the variable. It is registered as a protected string.
    * @param f_value The value.
    * @return The VM state.
    */
   buzzvm_state Register(const std::string& str_key,
                         Real f_value);

   /**
    * Stores an angle in a global variable, as a float in radians.
    * @param str_key The name of the variable. It is registered as a protected string.
    * @param c_angle The angle.
    * @return The VM state.
    */
   buzzvm_state Register(const std::string& str_key,
                         const CRadians& c_angle);

   /**
    * Stores a vector in a global variable, as a table with the keys x, y and z.
    * @param str_key The name of the variable. It is registered as a protected string.
    * @param c_vec The vector.
    * @return The VM state.
    */
   buzzvm_state Register(const std::string& str_key,
                         const CVector3& c_vec);
   
   /**
    * Stores an orientation in a global variable, as a table with the keys yaw, pitch and roll.
    * The angles are floats in radians.
    * @param str_key The name of the variable. It is registered as a protected string.
    * @param c_quat The orientation.
    * @return The VM state.
    */
   buzzvm_state Register(const std::string& str_key,
                         const CQuaternion& c_quat);
   
   /**
    * Stores a color in a global variable, as a table with the keys red, green and blue.
    * The values are integers in [0,255].
    * @param str_key The name of the variable. It is registered as a protected string.
    * @param c_color The color.
    * @return The VM state.
    */
   buzzvm_state Register(const std::string& str_key,
                         const CColor& c_color);

   /**
    * Stores an object in a table under a string key.
    * @param t_table The table.
    * @param str_key The key. It is registered as a protected string.
    * @param t_obj The object.
    * @return The VM state.
    */
   buzzvm_state TablePut(buzzobj_t t_table,
                         const std::string& str_key,
                         buzzobj_t t_obj);

   /**
    * Stores an integer in a table under a string key.
    * @param t_table The table.
    * @param str_key The key. It is registered as a protected string.
    * @param n_value The value.
    * @return The VM state.
    */
   buzzvm_state TablePut(buzzobj_t t_table,
                         const std::string& str_key,
                         SInt32 n_value);

   /**
    * Stores a number in a table under a string key, as a float.
    * @param t_table The table.
    * @param str_key The key. It is registered as a protected string.
    * @param f_value The value.
    * @return The VM state.
    */
   buzzvm_state TablePut(buzzobj_t t_table,
                         const std::string& str_key,
                         Real f_value);

   /**
    * Stores an angle in a table under a string key, as a float in radians.
    * @param t_table The table.
    * @param str_key The key. It is registered as a protected string.
    * @param c_angle The angle.
    * @return The VM state.
    */
   buzzvm_state TablePut(buzzobj_t t_table,
                         const std::string& str_key,
                         const CRadians& c_angle);

   /**
    * Stores a vector in a table under a string key, as a new table with the keys x, y and z.
    * @param t_table The table.
    * @param str_key The key. It is registered as a protected string.
    * @param c_vec The vector.
    * @return The VM state.
    */
   buzzvm_state TablePut(buzzobj_t t_table,
                         const std::string& str_key,
                         const CVector3& c_vec);

   /**
    * Stores an orientation in a table under a string key, as a new table with the keys yaw, pitch and roll.
    * The angles are floats in radians.
    * @param t_table The table.
    * @param str_key The key. It is registered as a protected string.
    * @param c_quat The orientation.
    * @return The VM state.
    */
   buzzvm_state TablePut(buzzobj_t t_table,
                         const std::string& str_key,
                         const CQuaternion& c_quat);

   /**
    * Stores a color in a table under a string key, as a new table with the keys red, green and blue.
    * The values are integers in [0,255].
    * @param t_table The table.
    * @param str_key The key. It is registered as a protected string.
    * @param c_color The color.
    * @return The VM state.
    */
   buzzvm_state TablePut(buzzobj_t t_table,
                         const std::string& str_key,
                         const CColor& c_color);

   /**
    * Stores an object in a table under an integer key.
    * @param t_table The table.
    * @param n_idx The key.
    * @param t_obj The object.
    * @return The VM state.
    */
   buzzvm_state TablePut(buzzobj_t t_table,
                         SInt32 n_idx,
                         buzzobj_t t_obj);

   /**
    * Stores an integer in a table under an integer key.
    * @param t_table The table.
    * @param n_idx The key.
    * @param n_value The value.
    * @return The VM state.
    */
   buzzvm_state TablePut(buzzobj_t t_table,
                         SInt32 n_idx,
                         SInt32 n_value);

   /**
    * Stores a number in a table under an integer key, as a float.
    * @param t_table The table.
    * @param n_idx The key.
    * @param f_value The value.
    * @return The VM state.
    */
   buzzvm_state TablePut(buzzobj_t t_table,
                         SInt32 n_idx,
                         Real f_value);

   /**
    * Stores an angle in a table under an integer key, as a float in radians.
    * @param t_table The table.
    * @param n_idx The key.
    * @param c_angle The angle.
    * @return The VM state.
    */
   buzzvm_state TablePut(buzzobj_t t_table,
                         SInt32 n_idx,
                         const CRadians& c_angle);

   /**
    * Stores a vector in a table under an integer key, as a new table with the keys x, y and z.
    * @param t_table The table.
    * @param n_idx The key.
    * @param c_vec The vector.
    * @return The VM state.
    */
   buzzvm_state TablePut(buzzobj_t t_table,
                         SInt32 n_idx,
                         const CVector3& c_vec);

   /**
    * Stores an orientation in a table under an integer key, as a new table with the keys yaw, pitch and roll.
    * The angles are floats in radians.
    * @param t_table The table.
    * @param n_idx The key.
    * @param c_quat The orientation.
    * @return The VM state.
    */
   buzzvm_state TablePut(buzzobj_t t_table,
                         SInt32 n_idx,
                         const CQuaternion& c_quat);

   /**
    * Stores a color in a table under an integer key, as a new table with the keys red, green and blue.
    * The values are integers in [0,255].
    * @param t_table The table.
    * @param n_idx The key.
    * @param c_color The color.
    * @return The VM state.
    */
   buzzvm_state TablePut(buzzobj_t t_table,
                         SInt32 n_idx,
                         const CColor& c_color);

protected:

   /**
    * Registers the global variables and functions of the controller in the VM.
    * They are @c controller (user data that points to this object),
    * log(), and the table @c debug with debug.print(), debug.set_color(),
    * debug.rays.add() and debug.rays.clear(). If the robot has a
    * positioning sensor, the table also has debug.trajectory.enable(),
    * debug.trajectory.disable() and debug.trajectory.clear().
    * The controllers of specific robots override this method to add their
    * own functions, and call this version too.
    * @return The VM state.
    */
   virtual buzzvm_state RegisterFunctions();

   /**
    * Processes the messages received through the range-and-bearing sensor.
    * Resets the neighbor data, adds each sender to the neighbors with its
    * distance and bearings, appends its messages to the Buzz input queue,
    * and then processes the queue with buzzvm_process_inmsgs().
    */
   virtual void ProcessInMsgs();

   /**
    * Sends the Buzz output messages through the range-and-bearing actuator.
    * Puts the robot id and as many messages as fit in the packet, and pads
    * the rest with zeros. A message that would never fit is discarded with
    * an error. Then sets the table debug.msgqueue with the number of queued
    * messages: total, broadcast, vstig and swarm.
    */
   virtual void ProcessOutMsgs();

   /**
    * Stores the sensor readings in global variables.
    * Sets @c pose (position and orientation) if the robot has a positioning
    * sensor, and @c battery (available_charge and time_left) if it has a
    * battery sensor. The controllers of specific robots override this
    * method to add their own sensors, and call this version too.
    */
   virtual void UpdateSensors();

protected:

   /** Pointer to the range and bearing actuator */
   CCI_RangeAndBearingActuator*  m_pcRABA;
   /** Pointer to the range and bearing sensor */
   CCI_RangeAndBearingSensor* m_pcRABS;
   /** Pointer to the positioning sensor */
   CCI_PositioningSensor* m_pcPos;
   /** Pointer to the battery sensor */
   CCI_BatterySensor* m_pcBattery;

   /** The robot numeric id */
   UInt16 m_unRobotId;
   /** Buzz VM state */
   buzzvm_t m_tBuzzVM;
   /** Buzz debug info */
   buzzdebug_t m_tBuzzDbgInfo;
   /** Name of the bytecode file */
   std::string m_strBytecodeFName;
   /** Name of the debug info file */
   std::string m_strDbgInfoFName;
   /** The actual bytecode */
   CByteArray m_cBytecode;
   /** Debugging information */
   SDebug m_sDebug;
   /** The random number generator */
   CRandom::CRNG* m_pcRNG;

public:
   
   /** Mutex for trajectory tracking */
   static pthread_mutex_t TRAJECTORY_MUTEX;
   /** List of controllers with trajectory tracking enabled */
   static CSet<CBuzzController*> TRAJECTORY_CONTROLLERS;
   /**
    * Enables trajectory tracking in a controller.
    * @param pc_cntr The controller.
    * @param n_max_points The number of points to keep.
    */
   static void DebugTrajectoryEnable(CBuzzController* pc_cntr,
                                SInt32 n_max_points) {
      pc_cntr->GetARGoSDebugInfo().TrajectoryEnable(n_max_points);
      pthread_mutex_lock(&TRAJECTORY_MUTEX);
      TRAJECTORY_CONTROLLERS.insert(pc_cntr);
      pthread_mutex_unlock(&TRAJECTORY_MUTEX);
   }
   /**
    * Disables trajectory tracking in a controller.
    * @param pc_cntr The controller.
    */
   static void DebugTrajectoryDisable(CBuzzController* pc_cntr) {
      pc_cntr->GetARGoSDebugInfo().TrajectoryDisable();
      pthread_mutex_lock(&TRAJECTORY_MUTEX);
      TRAJECTORY_CONTROLLERS.erase(pc_cntr);
      pthread_mutex_unlock(&TRAJECTORY_MUTEX);
   }
};

#include <argos3/core/utility/plugins/vtable.h>

/**
 * Registers a robot type as one that has a Buzz controller.
 * Use it once in a .cpp file, with the entity class of the robot, for
 * example REGISTER_BUZZ_ROBOT(CFootBotEntity). It defines a static object
 * whose constructor adds the type to CBuzzController::BUZZ_ROBOTS().
 * @param ROBOT_TYPE The entity class of the robot.
 */
#define REGISTER_BUZZ_ROBOT(ROBOT_TYPE)                                 \
   class C ## ROBOT_TYPE ## BuzzController ## Proxy {                   \
   public:                                                              \
   C ## ROBOT_TYPE ## BuzzController ## Proxy() {                       \
      CBuzzController::BUZZ_ROBOTS()[GetTag<ROBOT_TYPE,CEntity>()] = true; \
   }                                                                    \
   };                                                                   \
   C ## ROBOT_TYPE ## BuzzController ## Proxy ROBOT_TYPE ## BuzzController ## _p;

#endif
