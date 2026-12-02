/*-----------------------------------------------------------------------------
 * Copyright (c) 2024, UChicago Argonne, LLC
 * See LICENSE file.
 *---------------------------------------------------------------------------*/

#ifndef BLUESKY_COMM_H
#define BLUESKY_COMM_H

//---------------------------------------------------------------------------

#include <QJsonObject>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStringList>
#include <zmq.hpp>
#include "mvc/BlueskyPlan.h"
#include <string>
#include <memory>


#include "core/defines.h"
//---------------------------------------------------------------------------


class BlueskyComm 
{

public:

   /**
    * Constructor.
    */
   BlueskyComm(zmq::context_t &context, QString str_ip)
   {
        if(str_ip.length() > 0)
        {
            try
            {
                std::string conn_str = "tcp://"+str_ip.toStdString()+":60615";
                _zmq_comm_socket = std::make_unique<zmq::socket_t>(context, ZMQ_REQ);
                // Every call on this socket is a blocking round trip made from the
                // GUI thread. A REQ connect() to a dead peer succeeds immediately
                // and send() only queues, so without these timeouts an unreachable
                // or hung QServer freezes the whole application in recv() with no
                // way out but force-quit. _send_and_receive() already resets the
                // socket when an exchange fails, so a timeout degrades cleanly.
                _zmq_comm_socket->set(zmq::sockopt::rcvtimeo, 5000);
                _zmq_comm_socket->set(zmq::sockopt::sndtimeo, 5000);
                _zmq_comm_socket->set(zmq::sockopt::linger, 0);
                _zmq_comm_socket->connect(conn_str);
            }
            catch (const zmq::error_t& error)
            {
                logE << "Could not connect to QServer: " << error.what() << "\n";
                _zmq_comm_socket.reset();
            }
            catch (const std::exception& error)
            {
                logE << "Could not initialize QServer connection: " << error.what() << "\n";
                _zmq_comm_socket.reset();
            }
        }
        else
        {
            logW<<"QServer ip address is blank, Can not connect!\n";
        }
   }

    //---------------------------------------------------------------------------

    QByteArray gen_send_mesg(QString method, std::map<QString, QString> *params)
    {
        QJsonDocument doc;
        QJsonObject obj;
        obj["method"] = method;
        if(params != nullptr)
        {
            QJsonObject jparams;
            for( auto itr : *params )
            {
                jparams[itr.first] = itr.second ;
            }
            obj["params"] = jparams;
        }
        doc.setObject(obj);
        return doc.toJson();
    }

    //---------------------------------------------------------------------------

    QByteArray gen_send_mesg2(QString method, QJsonObject &params)
    {
        QJsonDocument doc;
        QJsonObject obj;
        obj["method"] = method;
        obj["params"] = params;
        doc.setObject(obj);
        return doc.toJson();
        //QString str = QString::fromUtf8(doc.toJson());
        //str.replace(": true", ": True");
        //str.replace(": false", ": False");
        //return str.toUtf8();
    }

    //---------------------------------------------------------------------------

    QJsonObject plan_to_json_item(const BlueskyPlan& plan)
    {
        /*
            {'name': 'count',
            'args': [['det1', 'det2']],
            'kwargs': {'num': 10, 'delay': 1},
            'item_type': 'plan',
            'user': 'qserver-cli',
            'user_group': 'primary',
            'item_uid': 'f66d959f-12e2-43a5-a67d-01b3d40b4f43'}
        */

        QJsonObject item;
        
        if(plan.uuid.length() > 0)
        {
            item["item_uid"] = plan.uuid;
        }
        item["name"] = plan.type;
        item["item_type"] = "plan";
        QJsonObject meta;
        meta["name"] = plan.name;
        item["meta"] = meta;
        QJsonArray args;
        QJsonObject kwargs;
        for(auto itr: plan.parameters)
        {
            /*
            if(itr.name == "detectors") 
            {
                QJsonArray inner_args; // need this for bluesky or it doesn't work
                QStringList sarr = itr.default_val.split(",");
                for(auto sitr : sarr)
                {
                    inner_args.append(QJsonValue::fromVariant(sitr));
                }
                args.append(inner_args);
            }
            */
            if(itr.default_val.length() > 0)
            {
                if(itr.kind == BlueskyParamType::String)
                {
                    kwargs[itr.name] = itr.default_val;
                }
                else if(itr.kind == BlueskyParamType::Bool)
                {
                    QVariant v = itr.default_val;
                    kwargs[itr.name] = QJsonValue::fromVariant(v.toBool());
                }
                else if(itr.kind == BlueskyParamType::Double)
                {
                    kwargs[itr.name] = QJsonValue::fromVariant(itr.default_val.toDouble());
                }
            }
        }
        item["kwargs"] = kwargs;
        item["args"] = args;
        //qDebug()<<item;
       return item;
    }

    //---------------------------------------------------------------------------

    bool open_env(QString &msg)
    {
        // 
        bool ret = false;

        if(_zmq_comm_socket == nullptr)
        {
            return ret;
        }
        zmq::message_t message;
        QByteArray msg_arr = gen_send_mesg("environment_open", nullptr);
        zmq::message_t zmsg(msg_arr.data(), msg_arr.length());
        if (false == _send_and_receive(zmsg, message, msg))
        {
            return ret;
        }
        {
            QJsonObject reply = QJsonDocument::fromJson(QByteArray::fromRawData((char*)message.data(), message.size())).object();
            if(reply.contains("success"))
            {
                QVariant v = reply.value("success").toVariant();
                QString strV = v.toString().toLower();
                if(strV == u"true" || strV == "true")
                {
                    ret = true;
                }
            }
            if(reply.contains("msg"))
            {
                msg = reply["msg"].toString();
            }
        }
        return ret;
    }

    //---------------------------------------------------------------------------

    bool close_env(QString &msg)
    {
        // 
        bool ret = false;
        if(_zmq_comm_socket == nullptr)
        {
            return ret;
        }
        zmq::message_t message;
        QByteArray msg_arr = gen_send_mesg("environment_close", nullptr);
        zmq::message_t zmsg(msg_arr.data(), msg_arr.length());
        if (false == _send_and_receive(zmsg, message, msg))
        {
            return ret;
        }
        {
            QJsonObject reply = QJsonDocument::fromJson(QByteArray::fromRawData((char*)message.data(), message.size())).object();
            if(reply.contains("success"))
            {
                QVariant v = reply.value("success").toVariant();
                QString strV = v.toString().toLower();
                if(strV == u"true" || strV == "true")
                {
                    ret = true;
                }
            }
            if(reply.contains("msg"))
            {
                msg = reply["msg"].toString();
            }
        }
        return ret;
    }
    
    //---------------------------------------------------------------------------

    bool start_queue(QString &msg)
    {
        // 
        bool ret = false;
        if(_zmq_comm_socket == nullptr)
        {
            return ret;
        }
        zmq::message_t message;
        QByteArray msg_arr = gen_send_mesg("queue_start", nullptr);
        zmq::message_t zmsg(msg_arr.data(), msg_arr.length());
        if (false == _send_and_receive(zmsg, message, msg))
        {
            return ret;
        }
        {
            QJsonObject reply = QJsonDocument::fromJson(QByteArray::fromRawData((char*)message.data(), message.size())).object();
            if(reply.contains("success"))
            {
                QVariant v = reply.value("success").toVariant();
                QString strV = v.toString().toLower();
                if(strV == u"true" || strV == "true")
                {
                    ret = true;
                }
            }
            if(reply.contains("msg"))
            {
                msg = reply["msg"].toString();
            }
        }
        return ret;
    }

    //---------------------------------------------------------------------------

    bool stop_queue(QString &msg)
    {
        // 
        bool ret = false;
        if(_zmq_comm_socket == nullptr)
        {
            return ret;
        }
        zmq::message_t message;
        QByteArray msg_arr = gen_send_mesg("queue_stop", nullptr);
        zmq::message_t zmsg(msg_arr.data(), msg_arr.length());
        if (false == _send_and_receive(zmsg, message, msg))
        {
            return ret;
        }
        {
            QJsonObject reply = QJsonDocument::fromJson(QByteArray::fromRawData((char*)message.data(), message.size())).object();
            if(reply.contains("success"))
            {
                QVariant v = reply.value("success").toVariant();
                QString strV = v.toString().toLower();
                if(strV == u"true" || strV == "true")
                {
                    ret = true;
                }
            }
            if(reply.contains("msg"))
            {
                msg = reply["msg"].toString();
            }
        }
        return ret;
    }

    //---------------------------------------------------------------------------

    bool queue_plan(QString &msg, BlueskyPlan& plan)
    {
        bool ret = false;
        if(_zmq_comm_socket == nullptr)
        {
            return ret;
        }
        zmq::message_t message;
        
        QJsonObject params;
        params["item"] = plan_to_json_item(plan);
        params["user"] = "uProbeX";
        params["user_group"] = "primary";
        QByteArray msg_arr = gen_send_mesg2("queue_item_add", params);
        zmq::message_t zmsg(msg_arr.data(), msg_arr.length());
        if (false == _send_and_receive(zmsg, message, msg))
        {
            return ret;
        }
logI<<QString::fromUtf8(msg_arr).toStdString()<<"\n";
        {
            
            QJsonObject reply = QJsonDocument::fromJson(QByteArray::fromRawData((char*)message.data(), message.size())).object();
            
            if(reply.contains("success"))
            {
                QVariant v = reply.value("success").toVariant();
                QString strV = v.toString();
                if(strV == u"true")
                {
                    ret = true;
                }
            }
            if(reply.contains("msg"))
            {
                //msg = QString::fromUtf8(reply.value("msg").toString().toUtf8());
                msg = reply.value("msg").toString();
            }
            if(reply.contains("item"))
            {
                QJsonObject obj_item = reply.value("item").toObject();
                if(obj_item.contains("item_uid"))
                {
                    plan.uuid = obj_item.value("item_uid").toString();
                }
            }
        }
 
        return ret;
    }
    
    //---------------------------------------------------------------------------

    bool update_plan(QString &msg, BlueskyPlan& plan)
    {
        bool ret = false;
        if(_zmq_comm_socket == nullptr)
        {
            return ret;
        }
        zmq::message_t message;
        
        QJsonObject params;
        params["item"] = plan_to_json_item(plan);
        params["user"] = "uProbeX";
        params["user_group"] = "primary";
        QByteArray msg_arr = gen_send_mesg2("queue_item_update", params);
        zmq::message_t zmsg(msg_arr.data(), msg_arr.length());
        if (false == _send_and_receive(zmsg, message, msg))
        {
            return ret;
        }
logI<<QString::fromUtf8(msg_arr).toStdString()<<"\n";
        {
            QJsonObject reply = QJsonDocument::fromJson(QByteArray::fromRawData((char*)message.data(), message.size())).object();
            if(reply.contains("success"))
            {
                QVariant v = reply.value("success").toVariant();
                QString strV = v.toString().toLower();
                if(strV == u"true" || strV == "true")
                {
                    ret = true;
                }
            }
            if(reply.contains("msg"))
            {
                msg = reply["msg"].toString();
            }
            if(reply.contains("item"))
            {
                QJsonObject obj_item = reply["item"].toObject();
                if(obj_item.contains("item_uid"))
                {
                    plan.uuid = obj_item.value("item_uid").toString();
                }
            }
        }

        return ret;
    }
    

    //---------------------------------------------------------------------------
    
    bool movePlan(QString &msg, int srcRow, int destRow)
    {
        bool ret = false;
        if(_zmq_comm_socket == nullptr)
        {
            return ret;
        }
        zmq::message_t message;
        
        QJsonObject params;
        params["pos"] = srcRow;
        params["pos_dest"] = destRow;
        QByteArray msg_arr = gen_send_mesg2("queue_item_move", params);
        zmq::message_t zmsg(msg_arr.data(), msg_arr.length());
        if (false == _send_and_receive(zmsg, message, msg))
        {
            return ret;
        }
        {
            QJsonObject reply = QJsonDocument::fromJson(QByteArray::fromRawData((char*)message.data(), message.size())).object();
            if(reply.contains("success"))
            {
                QVariant v = reply.value("success").toVariant();
                QString strV = v.toString().toLower();
                if(strV == u"true" || strV == "true")
                {
                    ret = true;
                }
            }
            if(reply.contains("msg"))
            {
                msg = reply["msg"].toString();
            }
        }
        return ret;
    }

   //---------------------------------------------------------------------------
    
    bool removePlan(QString &msg, int row, BlueskyPlan& out_plan)
    {
        bool ret = false;
        if(_zmq_comm_socket == nullptr)
        {
            return ret;
        }
        zmq::message_t message;
        
        QJsonObject params;
        params["pos"] = row;
        QByteArray msg_arr = gen_send_mesg2("queue_item_remove", params);
        zmq::message_t zmsg(msg_arr.data(), msg_arr.length());
        if (false == _send_and_receive(zmsg, message, msg))
        {
            return ret;
        }
        {
            QJsonObject reply = QJsonDocument::fromJson(QByteArray::fromRawData((char*)message.data(), message.size())).object();
            if(reply.contains("success"))
            {
                QVariant v = reply.value("success").toVariant();
                QString strV = v.toString().toLower();
                if(strV == u"true" || strV == "true")
                {
                    ret = true;
                }
            }
            if(reply.contains("msg"))
            {
                msg = reply["msg"].toString();
            }
            if(reply.contains("item"))
            {
                QJsonObject obj_item = reply["item"].toObject();
                if(obj_item.contains("item_uid"))
                {
                    out_plan.uuid = obj_item.value("item_uid").toString();
                }
            }
        }
        return ret;
    }

   //---------------------------------------------------------------------------
    
    bool removePlan(QString &msg, QString uuid)
    {
        bool ret = false;
        if(_zmq_comm_socket == nullptr)
        {
            return ret;
        }
        zmq::message_t message;
        
        QJsonObject params;
        params["uid"] = uuid;
        QByteArray msg_arr = gen_send_mesg2("queue_item_remove", params);
        zmq::message_t zmsg(msg_arr.data(), msg_arr.length());
        if (false == _send_and_receive(zmsg, message, msg))
        {
            return ret;
        }
        {
            QJsonObject reply = QJsonDocument::fromJson(QByteArray::fromRawData((char*)message.data(), message.size())).object();
            if(reply.contains("success"))
            {
                QVariant v = reply.value("success").toVariant();
                QString strV = v.toString().toLower();
                if(strV == u"true" || strV == "true")
                {
                    ret = true;
                }
            }
            if(reply.contains("msg"))
            {
                msg = reply["msg"].toString();
            }
        }
        return ret;
    }

    //---------------------------------------------------------------------------

    void parse_args(const QJsonObject& kwargs, BlueskyPlan &plan)
    {
        for(auto pitr : kwargs.keys())
        {
            //logit_s<<pitr.toStdString()<<" : "<<kwargs.value(pitr).toVariant().toString().toStdString()<<" -- ";
            BlueskyParam bsp;
            bsp.name = pitr;
            bsp.setValue( kwargs.value(pitr).toVariant());
            plan.parameters.push_back(bsp);
        }
        //logit_s<<"\n ";
    }

    //---------------------------------------------------------------------------

    bool get_avail_scans(std::map<QString, BlueskyPlan> &plans, QString &msg)
    {
        bool ret = false;
        zmq::message_t message;
        
        //params["user_group"] = "primary";
        //obj["params"] = params;
        if(_zmq_comm_socket == nullptr)
        {
            return ret;
        }
        // Like get_queued_scans() and get_scan_history(), start from empty. The
        // caller passes a long lived member, and the parse below push_back()s
        // onto plans[name].parameters, so without this every Update press
        // appends another copy of every parameter to every plan.
        plans.clear();
        std::map<QString, QString> params;
        params["user_group"] = "primary";
        QByteArray msg_arr = gen_send_mesg("plans_allowed", &params);
        zmq::message_t zmsg(msg_arr.data(), msg_arr.length());
        if (false == _send_and_receive(zmsg, message, msg))
        {
            return ret;
        }
        {
logI<<message.to_string()<<"\n";
            QJsonObject reply = QJsonDocument::fromJson(QByteArray::fromRawData((char*)message.data(), message.size())).object();
            if(reply.contains("success"))
            {
                QVariant v = reply.value("success").toVariant();
                QString strV = v.toString().toLower();
                if(strV == u"true" || strV == "true")
                {
                    ret = true;
                }
            }
            if(reply.contains("plans_allowed"))
            {
                QJsonObject iojb = reply["plans_allowed"].toObject();
                QStringList lili = iojb.keys();
                for(auto aaa : lili)
                {
                    logI<<aaa.toStdString()<<"\n";
                }
                for( auto itr : iojb)
                {
                    QJsonObject pobj = itr.toObject();
                    if(pobj.contains("name"))
                    {
                        logI<<pobj.value("name").toString().toStdString()<<"\n";
                        plans[pobj.value("name").toString()].name = pobj.value("name").toString();
                        if(pobj.contains("description"))
                        {
                            plans[pobj.value("name").toString()].description = pobj.value("description").toString();
                        }
                        if(pobj.contains("module"))
                        {
                            plans[pobj.value("name").toString()].module = pobj.value("module").toString();
                        }
                        if(pobj.contains("parameters"))
                        {
                            
                            QJsonArray params_obj = pobj["parameters"].toArray();

                            for( auto itr2 : params_obj)
                            {
                                BlueskyParam bsparam;
                                QJsonObject param = itr2.toObject();
                                if(param.contains("name"))
                                {
                                    bsparam.name = param.value("name").toString();
                                    if(param.contains("default"))
                                    {
                                        bsparam.kind = BlueskyParamType::String;
                                        bsparam.setValue(param.value("default").toVariant());
                                    }
                                    if(param.contains("description"))
                                    {
                                        bsparam.description = param.value("description").toString();
                                        if(bsparam.description.length() > 0)
                                        {
                                            // parse out type info if they have desc "type: desc"
                                            QStringList dlist = bsparam.description.split(":");
                                            if(dlist.count() > 1)
                                            {
                                                if(dlist[0].toLower() == "str" || dlist[0].toLower() == "string")
                                                {
                                                    bsparam.kind = BlueskyParamType::String;
                                                }
                                                else if(dlist[0].toLower() == "float" || dlist[0].toLower() == "double")
                                                {
                                                    bsparam.kind = BlueskyParamType::Double;
                                                }
                                                else if(dlist[0].toLower() == "bool")
                                                {
                                                    bsparam.kind = BlueskyParamType::Bool;
                                                }
                                            }
                                        }
                                    }
                                }
                                /* only have seen 1 and 3 and not sure what they mean
                                if(param.contains("kind"))
                                {
                                    QJsonObject kind = param["kind"].toObject();
                                    if(kind.contains("value"))
                                    {
                                        int tval = kind["value"].toInt();
                                        switch (tval)
                                        {
                                            case 1:
                                                bsparam.kind = BlueskyParamType::Numeral;
                                                break;
                                            case 3:
                                                bsparam.kind = BlueskyParamType::String;
                                                break;
                                            default:
                                                break;
                                        }
                                    }
                                }
                                */
                                plans[pobj.value("name").toString()].parameters.push_back(bsparam);
                            }
                        }
                    }
                    
                }
            }
            if(reply.contains("msg"))
            {
                msg = reply.value("msg").toString();
            }
        }
        return ret;
    }

    //---------------------------------------------------------------------------

    bool get_queued_scans(QString &msg, std::vector<BlueskyPlan> &queued_plans, BlueskyPlan &running_plan)
    {
        bool ret = false;
        if(_zmq_comm_socket == nullptr)
        {
            return ret;
        }
        running_plan.type = "";
        running_plan.uuid = "";
        running_plan.parameters.clear();
        zmq::message_t message;
        QByteArray msg_arr = gen_send_mesg("queue_get", nullptr); 
        zmq::message_t zmsg(msg_arr.data(), msg_arr.length());
        if (false == _send_and_receive(zmsg, message, msg))
        {
            return ret;
        }
        {
logI<<message.to_string()<<"\n";
            QJsonObject reply = QJsonDocument::fromJson(QByteArray::fromRawData((char*)message.data(), message.size())).object();
            if(reply.contains("success"))
            {
                QVariant v = reply.value("success").toVariant();
                QString strV = v.toString().toLower();
                if(strV == u"true" || strV == "true")
                {
                    ret = true;
                }
            }
            if(reply.contains("items"))
            {
                /*
                {'name': 'count',
                'args': [['det1', 'det2']],
                'kwargs': {'num': 10, 'delay': 1},
                'item_type': 'plan',
                'user': 'qserver-cli',
                'user_group': 'primary',
                'item_uid': 'f66d959f-12e2-43a5-a67d-01b3d40b4f43'}
                */
                queued_plans.clear();
                QJsonArray items = reply["items"].toArray();
                for( auto itr2 : items)
                {
                    BlueskyPlan plan;
                    QJsonObject param = itr2.toObject();
                    if(param.contains("name"))
                    {
                        plan.type = param.value("name").toString();
                    }
                    if(param.contains("args"))
                    {
                        parse_args(param["args"].toObject(), plan);
                    }
                    if(param.contains("kwargs"))
                    {
                        parse_args(param["kwargs"].toObject(), plan);
                    }
                    if(param.contains("user"))
                    {
                        plan.user = param.value("user").toString();
                    }
                    if(param.contains("meta"))
                    {
                        QJsonObject meta = param["meta"].toObject();
                        if(meta.contains("name"))
                        {
                            plan.name = meta.value("name").toString();
                        }
                    }
                    if(param.contains("item_uid"))
                    {
                        plan.uuid = param.value("item_uid").toString();
                    }
                    queued_plans.push_back(plan);
                }
            }
            if(reply.contains("running_item"))
            {
                /*
                "name": "count",
                "args": [
                    [
                        "det4",
                        "det3"
                    ]
                ],
                "kwargs": {
                    "num": 10,
                    "delay": 1
                },
                "item_type": "plan",
                "user": "qserver-cli",
                "user_group": "primary",
                "item_uid": "dacdd8fc-2903-490d-8027-7510d43fb1e2",
                "properties": {
                    "time_start": 1722889109.0853188
                }
                */

                QJsonObject running_item = reply["running_item"].toObject();
                if(running_item.contains("name"))
                {
                    running_plan.type =  running_item.value("name").toString();
                }
                if(running_item.contains("args"))
                {
                    parse_args(running_item["args"].toObject(), running_plan);
                }
                if(running_item.contains("kwargs"))
                {
                    parse_args(running_item["kwargs"].toObject(), running_plan);
                }
                if(running_item.contains("user"))
                {
                    running_plan.user =  running_item.value("user").toString();
                }
                if(running_item.contains("item_uid"))
                {
                    running_plan.uuid =  running_item.value("item_uid").toString();
                }
                if(running_item.contains("properties"))
                {
                    QJsonObject props = running_item["properties"].toObject();
                    if(props.contains("time_start"))
                    {
                        running_plan.result.time_start =  props["time_start"].toDouble();
                    }
                }
            }
            /*
            if(reply.contains("plan_queue_uid"))
            {

            }
            */
        }
        return ret;
    }
    
    //---------------------------------------------------------------------------
    
    bool clear_history(QString &msg)
    {
        bool ret = false;
        if(_zmq_comm_socket == nullptr)
        {
            return ret;
        }
        zmq::message_t message;
        QByteArray msg_arr = gen_send_mesg("history_clear", nullptr); 
        zmq::message_t zmsg(msg_arr.data(), msg_arr.length());
        if (false == _send_and_receive(zmsg, message, msg))
        {
            return ret;
        }
        {
            QJsonObject reply = QJsonDocument::fromJson(QByteArray::fromRawData((char*)message.data(), message.size())).object();
            msg = QString::fromUtf8((char*)message.data(), message.size());
            if(reply.contains("success"))
            {
                QVariant v = reply.value("success").toVariant();
                QString strV = v.toString().toLower();
                if(strV == u"true" || strV == "true")
                {
                    ret = true;
                }
            }
            if(reply.contains("msg"))
            {
                msg = reply.value("msg").toString();
            }
        }
        return ret;
    }

    //---------------------------------------------------------------------------

    bool get_scan_history(QString &msg, std::vector<BlueskyPlan> &finished_plans, bool raw_mesg=false)
    {
        bool ret = false;
        if(_zmq_comm_socket == nullptr)
        {
            return ret;
        }
        zmq::message_t message;
        QByteArray msg_arr = gen_send_mesg("history_get", nullptr); 
        zmq::message_t zmsg(msg_arr.data(), msg_arr.length());
        if (false == _send_and_receive(zmsg, message, msg))
        {
            return ret;
        }
        {
            if(raw_mesg)
            {
                msg = QString::fromUtf8((char*)message.data(), message.size());
                return true;
            }

            QJsonObject reply = QJsonDocument::fromJson(QByteArray::fromRawData((char*)message.data(), message.size())).object();
            if(reply.contains("success"))
            {
                QVariant v = reply.value("success").toVariant();
                QString strV = v.toString().toLower();
                if(strV == u"true" || strV == "true")
                {
                    ret = true;
                }
            }
            if(reply.contains("items"))
            {
                /*
                {'name': 'count',
                'args': [['det1', 'det2']],
                'kwargs': {'num': 10, 'delay': 1},
                'item_type': 'plan',
                'user': 'qserver-cli',
                'user_group': 'primary',
                'item_uid': 'f66d959f-12e2-43a5-a67d-01b3d40b4f43'}
                */
            finished_plans.clear();
                QJsonArray items = reply["items"].toArray();
                for( auto itr2 : items)
                {
                    BlueskyPlan plan;
                    QJsonObject param = itr2.toObject();
                    if(param.contains("name"))
                    {
                        plan.type = param["name"].toString();
                    }
                    if(param.contains("args"))
                    {
                        parse_args(param["args"].toObject(), plan);
                    }
                    if(param.contains("kwargs"))
                    {
                        parse_args(param["kwargs"].toObject(), plan);
                    }
                    if(param.contains("result"))
                    {
                            /*
                            {'exit_status': 'completed',
                        'run_uids': ['ab6e2ebc-effb-4385-8988-fff128e592c1'],
                        'scan_ids': [5],
                        'time_start': 1729088124.896845,
                        'time_stop': 1729088129.916682,
                        'msg': '',
                        'traceback': ''}}],
                        */
                        QJsonObject result = param["result"].toObject();
                        if(result.contains("exit_status"))
                        {
                            plan.result.exit_status = result["exit_status"].toString();
                        }
                        if(result.contains("msg"))
                        {
                            plan.result.msg = result["msg"].toString();
                        }
                        if(result.contains("traceback"))
                        {
                            plan.result.traceback = result["traceback"].toString();
                        }
                        if(result.contains("time_start"))
                        {
                            plan.result.time_start = result["time_start"].toDouble();
                        }
                        if(result.contains("time_stop"))
                        {
                            plan.result.time_stop = result["time_stop"].toDouble();
                        }
                        if(result.contains("run_uids"))
                        {
                            QJsonArray runs = result["run_uids"].toArray();
                            if(runs.size() > 0)
                            {
                                plan.result.run_uids = runs.at(0).toString();
                            }
                        }
                    }
                    if(param.contains("user"))
                    {
                        plan.user = param["user"].toString();
                    }
                    if(param.contains("meta"))
                    {
                        QJsonObject meta = param["meta"].toObject();
                        if(meta.contains("name"))
                        {
                            plan.name = meta["name"].toString();
                        }
                    }
                    if(param.contains("item_uid"))
                    {
                        plan.uuid = param["item_uid"].toString();
                    }
                    finished_plans.push_back(plan);
                }
            }
        }
        return ret;
    }

    //---------------------------------------------------------------------------

protected:

    bool _send_and_receive(zmq::message_t& request, zmq::message_t& response, QString& msg)
    {
        if (_zmq_comm_socket == nullptr)
        {
            msg = "QServer connection is unavailable.";
            return false;
        }

        try
        {
            zmq::send_result_t sent = _zmq_comm_socket->send(request, zmq::send_flags::none);
            if (false == sent.has_value())
            {
                msg = "QServer request could not be sent.";
                return false;
            }

            zmq::recv_result_t received = _zmq_comm_socket->recv(response, zmq::recv_flags::none);
            if (false == received.has_value())
            {
                msg = "QServer reply was not received.";
                return false;
            }
            return true;
        }
        catch (const zmq::error_t& error)
        {
            msg = QString("QServer communication failed: %1").arg(error.what());
            logE << msg.toStdString() << "\n";
        }
        catch (const std::exception& error)
        {
            msg = QString("QServer communication failed: %1").arg(error.what());
            logE << msg.toStdString() << "\n";
        }

        // A REQ socket cannot safely continue its send/receive state machine after
        // a failed exchange. Leave the object alive so callers fail cleanly rather
        // than repeatedly throwing from a poisoned socket.
        _zmq_comm_socket.reset();
        return false;
    }

    std::unique_ptr<zmq::socket_t> _zmq_comm_socket;

};


//---------------------------------------------------------------------------

#endif /*  */

//---------------------------------------------------------------------------
