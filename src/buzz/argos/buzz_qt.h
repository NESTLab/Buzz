#ifndef BUZZ_QT_H
#define BUZZ_QT_H

/**
 * @file buzz_qt.h
 * @brief ARGoS user function that adds the Buzz editor and inspector to the Qt interface.
 */

#include <argos3/plugins/simulator/visualizations/qt-opengl/qtopengl_user_functions.h>
#include <argos3/plugins/robots/foot-bot/simulator/footbot_entity.h>
#include <argos3/plugins/robots/spiri/simulator/spiri_entity.h>
#include <buzz/argos/buzz_controller.h>

class CBuzzQTMainWindow;
class CBuzzController;

using namespace argos;

/**
 * ARGoS QT-OpenGL user functions for Buzz.
 * They open the Buzz editor window and draw the debugging information of
 * the Buzz robots. Their name in the experiment file is buzz_qt.
 */
class CBuzzQT : public CQTOpenGLUserFunctions {

public:

   /** This shuts up CLang "hides overloaded method" warning */
   using CQTOpenGLUserFunctions::Draw;

public:

   CBuzzQT();

   virtual ~CBuzzQT();

   /**
    * Creates the Buzz editor window and shows it, unless the attribute
    * @c show_buzz_editor is false.
    * @param t_tree The XML node of the user functions.
    */
   virtual void Init(TConfigurationNode& t_tree);

   /**
    * Deletes the Buzz editor window.
    */
   virtual void Destroy();

   /**
    * Draws an entity.
    * Uses the drawing function registered for the type of the entity, if
    * there is one. Otherwise, if the entity is a Buzz robot, calls Draw()
    * with its controller.
    * @param c_entity The entity.
    */
   virtual void Call(CEntity& c_entity);

   /**
    * Draws the trajectories of the robots that have trajectory tracking on.
    */
   virtual void DrawInWorld();

protected:

   /**
    * Draws the debugging information of a Buzz robot.
    * Draws a text above the robot with its id and the debug message, and
    * the debug rays.
    * @param c_contr The controller of the robot.
    */
   virtual void Draw(CBuzzController& c_contr);

private:

   CBuzzQTMainWindow* m_pcEditor;

};

#endif
