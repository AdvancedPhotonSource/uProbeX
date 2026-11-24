/*-----------------------------------------------------------------------------
 * Copyright (c) 2012, UChicago Argonne, LLC
 * See LICENSE file.
 *---------------------------------------------------------------------------*/

#ifndef MAPS_WORKSPACE_CONTROLLER_H
#define MAPS_WORKSPACE_CONTROLLER_H

//---------------------------------------------------------------------------
#include <future>
#include <memory>
#include <QObject>
#include <QMainWindow>
#include <QDockWidget>
#include <mvc/MapsWorkspaceModel.h>
#include <mvc/MapsWorkspaceFilesWidget.h>
#include <mvc/ImageStackControlWidget.h>

class MapsWorkspaceController : public QObject
{

   Q_OBJECT

public:

   /**
    * Constructor.
    */
	MapsWorkspaceController(QObject* parent = nullptr);

   /**
    * Destructor.
    */
   ~MapsWorkspaceController();

   void setWorkingDir(QString path);

   void update_file_list() {if(_imgStackControllWidget!= nullptr){_imgStackControllWidget->update_file_list();}}

   /** Detach the display widgets before the workspace's models are freed. */
   void detach_all_models() {if(_imgStackControllWidget!= nullptr){_imgStackControllWidget->detachAllModels();}}

   MapsWorkspaceModel* get_model(){ return _mapsWorkspaceModel.get();}

   // Top level window for this workspace. Null once the user has closed it.
   QWidget* get_widget(){ return _imgStackControllWidget;}

   bool openRoiDialog();
   
signals:

	void controllerClosed(MapsWorkspaceController*);

public slots:

	void imgWidgetClosed();

protected:

	ImageStackControlWidget* _imgStackControllWidget;

	std::unique_ptr<MapsWorkspaceModel> _mapsWorkspaceModel;

	//QDockWidget *_maps_workspace_dock;

	//QDockWidget *_image_stack_control_dock;
};


//---------------------------------------------------------------------------

#endif /* MapsWorkspaceController_H_ */

//---------------------------------------------------------------------------

